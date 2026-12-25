# Firmware Architecture: Components, Tasks, and RISC-V Cores

This page explains how the PRG32 resident firmware is put together and where
each part runs on the RISC-V cores of the three firmware targets: the
ESP32-C6, the ESP32-P4, and the ESP32-C3 QEMU machine. All three build from
one ESP-IDF project and one source list
([one source for every target](platform_port.md#one-source-for-every-target));
they differ only in configuration, drivers, and the
[platform primitives](platform_port.md). The host engines PRG32-QT and
PRG32-iOS run the same cartridges without this firmware
([ecosystem](../ecosystem.md)).

## The RISC-V Cores of Each Target

| Target | Cores running PRG32 | ISA the firmware is compiled for | Clock | Other RISC-V cores on the board | Used by PRG32 |
|---|---|---|---|---|---|
| ESP32-C3 QEMU | 1 HP core | `rv32imc_zicsr_zifencei` | 160 MHz (emulated) | none | the one core |
| ESP32-C6 (`breadboard1`, `breadboard2`, `pcb1`, `prg32-pad`) | 1 HP core | `rv32imac_zicsr_zifencei` | 160 MHz | the C6's LP core | HP core only; the LP core is unused |
| ESP32-P4 (`p4devkit1_ili9341`, `p4devkit1_lt8912b`, `p4pc_olimex_hdmi`) | 2 HP cores (core 0, core 1) | `rv32imafc_zicsr_zifencei_xesppie` | 360 MHz (chip v1.3) | the P4's LP core; the DEV-KIT's ESP32-C6 companion chip (the Olimex ESP32-P4-PC has none) | both HP cores; the LP core is unused; the companion runs Espressif's ESP-Hosted firmware, not PRG32 code ([below](#the-esp32-c6-companion-of-the-esp32-p4)) |

The ISA and clock columns come from the build of each target
(`-march` in `build-*/compile_commands.json`, `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ`
in `build-*/sdkconfig`).

Cartridges do not follow the firmware's ISA. A portable cartridge is built
once for the common cartridge ISA, `rv32imc_zicsr_zifencei` with the `ilp32`
ABI (`tests/test_common_isa.py`), which every core above executes: the same
file runs on the C3, the C6, and either P4 core
([ABI](abi.md), [unified platform rules](../agents/unified_platform.md#compatibility)).
The P4's floating-point unit and its `xesppie` vector extension are used only
by firmware code that the compiler or ESP-IDF chooses to use them for;
cartridges never see them.

## Firmware Components

| Component | Contents | Runs in |
|---|---|---|
| `main/` | `app_main()`: boot, the READY screen, the setup menus, and the frame loop that calls the running cartridge | the main task |
| `components/prg32/` | the runtime: cartridge loader and [ABI table](abi.md), [framebuffer](platform_port.md#one-framebuffer) and display drivers, input ([input rules](platform_port.md#input-rules)), USB HID host (P4), [device protocol](usb_protocol.md), Wi-Fi, Ethernet (P4), HTTP API, Store, scores, multiplayer, metrics, [saves](save_abi.md), [storage](platform_port.md#storage-prg32_storage), and the [platform primitives](platform_port.md) | the main task, and the service tasks below |
| `components/prg32_audio/` | the [portable audio engine](#portable-audio-engine) and the [MOD player](#mod-player), plus the audio task and the I2S or QEMU output | the audio task |
| ESP-IDF and managed components | FreeRTOS, drivers, lwIP, `esp_http_server`, mDNS, `usb_host_hid` (P4), `esp_hosted` and `esp_wifi_remote` (P4) | their own tasks and interrupts |

[Repository structure](../repository_structure.md) lists every file.

## Tasks and Core Allocation

FreeRTOS is the operating system of every firmware target. On the
single-core ESP32-C6 and QEMU ESP32-C3 (`CONFIG_FREERTOS_UNICORE`) every task
shares the one core and the priorities alone decide what runs. On the
dual-core ESP32-P4 a task is either pinned to one core or free
(`tskNO_AFFINITY`): a free task runs on whichever core is available when it
becomes ready. PRG32 pins only the two time-critical parts, the cartridge
and the audio, to different cores, and leaves the services free:

| Task | Source | Priority | Stack | ESP32-C6 and QEMU | ESP32-P4 |
|---|---|---:|---:|---|---|
| main (`app_main`): cartridge frames, setup menus, READY screen | `main/main.c` | 1 (ESP-IDF default) | 3,584 B | the one core | **core 0** (`CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0`) |
| `prg32_audio`: engine render and output | `components/prg32_audio/audio.c` | `tskIDLE_PRIORITY + 6` | 3,072 B (4,096 B on QEMU) | the one core | **core 1** (`CONFIG_PRG32_AUDIO_TASK_CORE_1`, [audio task core](audio_engine.md#audio-task-core)) |
| `prg32_flush`: sends the dirty rectangle to the panel | `prg32_framebuffer.c` | 4 | 2,560 B | the one core | free; core 1 on the [HDMI profiles](../hardware/lt8912b_hdmi.md#frame-time) |
| `prg32_usb`: [device protocol](usb_protocol.md) on USB Serial/JTAG (C6) or UART0 | `prg32_usb_protocol.c` | 5 | | the one core | free |
| `usb_lib`, `usb_hid`, `usb_log`: USB host and HID devices | `prg32_usb_hid.c` | 2, 5, 2 | | not built | free (the HID driver's own task too: `core_id = tskNO_AFFINITY`) |
| HTTP server ([API](api.md)) | `prg32_http_games.c` | ESP-IDF default | 6,144 B | the one core | free |
| `prg32_mp_disc`, `prg32_mp_netup`, `prg32_eth_poll`: multiplayer | `prg32_multiplayer.c` | 4, 3 | | the one core | free |
| `prg32_metrics`: metrics upload, only while a run uploads | `prg32_metrics.c` | | 8 KiB | the one core | free |
| ESP-IDF: `esp_timer` | | | | the one core | core 0 (`CONFIG_ESP_TIMER_TASK_AFFINITY_CPU0`, its interrupt too) |
| ESP-IDF: mDNS | | | | the one core | core 0 (`CONFIG_MDNS_TASK_AFFINITY_CPU0`) |
| ESP-IDF: lwIP `tcpip`, FreeRTOS timers, pthreads | | | | the one core | free |
| ESP-Hosted host tasks (SDIO link to the companion) | `esp_hosted` | its defaults | | not built | its defaults; PRG32 does not change them |

Empty cells are set in the source file named on the row and are not repeated
here. PRG32 sets no interrupt affinity of its own: an ESP-IDF driver
allocates its interrupt on the core that installs it.

Why this split:

- **The cartridge stays on one core.** A cartridge runs only inside the main
  task, so on the P4 it always runs on core 0. Every entry call into the
  cartridge holds the cartridge lock that a replacement takes, so a new
  upload never overwrites code that the other core is executing, and after
  the copy `prg32_port_exec_sync()` writes back the data cache and
  invalidates the instruction caches of both cores
  ([platform primitives](platform_port.md)). These were checked for
  requirement P4-01 ([traceability](../../evidence/traceability.md)).
- **The audio has a core of its own.** With the audio task on core 1 the
  longest audio buffer measured 4.2 ms with every one of the 32 voices busy;
  on core 0, next to the cartridge and the network tasks, 8.1 ms
  ([measurements](audio_engine.md#audio-task-core)). The task is the
  highest-priority PRG32 task on every target, so on the single-core chips it
  preempts the frame loop whenever its output queue needs a buffer.
- **Services float.** Display flushing (except to HDMI), the device protocol,
  USB, HTTP, and networking are free on the P4, so FreeRTOS spreads them over both cores;
  their work is short and event-driven.
- **Shared state is guarded across cores.** Short critical sections use the
  `prg32_port_lock` spinlock, which also holds off the second core
  ([synchronization](platform_port.md)); longer sections use FreeRTOS
  mutexes, as the audio engine lock does.

Rules for changes: pin a new task only with a measured reason, and record
the measurement in [`evidence/`](../../evidence/README.md); keep cartridge
calls in the main task; use the Kconfig choice
`PRG32_AUDIO_TASK_CORE_CHOICE` (any core, core 0, or core 1) to move the
audio task, never a target check in common code.

## The ESP32-C6 Companion of the ESP32-P4

The ESP32-P4 has no radio. The Waveshare ESP32-P4-Module DEV-KIT carries an
ESP32-C6 module next to it, joined by a 4-bit SDIO bus. That C6 is a second,
separate RISC-V computer: it runs Espressif's ESP-Hosted coprocessor
firmware on its own HP core and radios, never PRG32 code. To PRG32 it is a
network adapter:

```text
ESP32-P4                                                    ESP32-C6 module
PRG32 prg32_wifi.c, HTTP, Store, scores, multiplayer
  -> ESP-IDF esp_wifi API
  -> esp_wifi_remote (forwards every esp_wifi call)
  -> esp_hosted host driver  ==== SDIO, 4-bit, 40 MHz ====>  ESP-Hosted
                                                             coprocessor firmware
                                                             -> 2.4 GHz Wi-Fi radio
```

The PRG32 Wi-Fi code is the same as on the ESP32-C6 boards, where the radio
is on the chip that runs PRG32. The C6 module also has a Bluetooth LE radio,
and ESP-Hosted can carry Bluetooth too, but PRG32 does not use it: Bluetooth
and Bluetooth LE input were removed from the plan and the firmware on
2026-12-07 to keep RAM for games. The link settings, the companion's
firmware version, its RAM cost, and the Bluetooth history are in
[ESP32-P4: Wi-Fi and Bluetooth through the ESP32-C6](../usage/esp32p4.md#wi-fi-and-bluetooth-through-the-esp32-c6).

## Portable Audio Engine

The audio engine is plain C with no target conditionals, so the same
cartridge sounds the same on every target. The full specification, number by
number, is the [audio engine reference](audio_engine.md); this section is the
map.

**Files.** `components/prg32_audio/`: `audio_mixer.c` (voices, mixing, the
logical clock, the render step), `audio_synth.c` (oscillators, envelope,
filter), `audio_tracker.c` (the `AUD0` tracker), `audio_mod.c` (the MOD
player), and `audio_assets.c` (registration, `AUD0` loading, the default
instrument) form the portable engine; the host golden harness compiles them
unchanged. `audio.c` and `audio_i2s.c` are the platform part: the audio
task, the lock, and the output.

**One logical rate.** The engine always renders at 22050 Hz
(`PRG32_AUDIO_ENGINE_RATE`), in fixed point. Engine time is the number of
frames rendered, never a wall clock, so tempo and every scheduled event land
on the same sample on every target and at every buffer size
([logical audio clock](audio_engine.md#logical-audio-clock)). Only the
[output stage](audio_engine.md#output-stage) differs per target:

| Target | Engine | Output | Voices | Output device | Audio task |
|---|---:|---:|---:|---|---|
| ESP32-C3 QEMU | 22050 Hz | 22050 Hz | 8 | UART to the host player | the one core |
| ESP32-C6 | 22050 Hz | 22050 Hz | 8 | I2S to a MAX98357A, or a UDA1334A DAC with `--audio uda1334` | the one core |
| ESP32-P4 | 22050 Hz | 48000 Hz, resampled with an anti-aliasing filter | 32 | I2S to the DEV-KIT's ES8311 codec (MCLK from the audio PLL), or a UDA1334A DAC with `--audio uda1334` | core 1 |

**What a cartridge gets** (each a feature bit, so a cartridge can require
it and older firmware refuses it cleanly; see [ABI](abi.md)):

| Feature | ABI | Reference |
|---|---|---|
| Notes, instruments, PCM samples, `AUD0` tracks | 1.0 onward | [polyphony](audio_polyphony.md), [notes](audio_note_internals.md), [tracks](audio_track_internals.md) |
| 16-bit samples and interpolation (`audio_pcm16`) | 1.9 kept | [16-bit samples](audio_engine.md#16-bit-samples-and-interpolation) |
| Music and SFX buses, counted voice losses (`audio_buses`) | 1.10 | [buses](audio_engine.md#buses-and-lost-voices) |
| Time-stamped calls (`audio_schedule`) | 1.11 | [scheduled commands](audio_engine.md#scheduled-commands) |
| Voice count and per-bus reserves (`audio_voices`) | 1.12 | [voices and reserves](audio_engine.md#voices-and-reserves) |
| MOD playback (`audio_mod`, `audio_mod_extended`, `audio_mod_invert_loop`) | 1.13 | [MOD player](#mod-player) |
| Samples of any length (`audio_long_samples`) | 1.13 kept | [long samples](audio_engine.md#long-samples) |
| A channel mix per bus, scheduled volume, pan, and tempo (`audio_mix`) | 1.14 | [channel mix](audio_engine.md#channel-mix-per-bus) |
| Voice handles and safe sample unload (`audio_handles`) | 1.15 | [voice handles](audio_engine.md#voice-handles) |

**How sameness is checked.** The [golden vectors](golden_vectors.md) hold
the SHA-256 of the engine's PCM for every scenario. `prg32 <target>
audio-selftest` makes a board or QEMU render the same scenarios and compares
the hashes: all equal on QEMU, the C6 `pcb1`, and the P4
([board PCM self-test](audio_engine.md#board-pcm-self-test)). The
[stress](audio_engine.md#board-stress-test) and
[soak](audio_engine.md#board-soak-test) tests check the output under load.

## MOD Player

PRG32 plays ProTracker-style MOD modules with its own player,
`components/prg32_audio/audio_mod.c`, written for the project from the
published format; it contains no third-party player code. It is part of the
portable engine, so a module plays the same samples on every target.

| Property | Value |
|---|---|
| Calls | `prg32_audio_mod_play(mod, size, flags)` (with `PRG32_AUDIO_MOD_LOOP`), `prg32_audio_mod_stop()`, `prg32_audio_mod_position()` |
| Memory | reads the module in place from the cartridge's own array; allocates nothing; only `EFx` keeps its inverted loop bytes in RAM |
| Channels | 1 to 32, from the tag at byte 1080 (`M.K.`, `xCHN`, `xxCH`, `CD81`, `OKTA`, `TDZx`, ...), at most the engine's voices: 8 on the C6 and QEMU, 32 on the P4 |
| Voices | channel `c` plays on voice `c`, on the music bus, under the SFX reserve rules; Amiga-style panning, `8xx` and `E8x` pan control |
| Timing | ticks of `2500 / bpm` ms counted on the engine's logical clock, so the tempo is exact and independent of the buffer size |
| Effects | every ProTracker effect: arpeggio, portamentos, vibrato, tremolo, offsets, slides, jumps, breaks, every `E` command including the Amiga filter, pattern loop and delay, and `EFx` invert loop |
| Feature bits | `audio_mod` (ABI 1.13, 4 channels), `audio_mod_extended` (1 to 32 channels, every `E` command, `8xx`), `audio_mod_invert_loop` (`EFx`) |
| Demo | the [MOD Demo](../../cartridges/moddemo/README.md) cartridge |

The accepted formats, every check and error code, the pitch and volume
formulas, and the effect table are in
[MOD playback](audio_engine.md#mod-playback).

## Related Documentation

- [Platform primitives](platform_port.md): the target-specific layer
- [ESP32-P4](../usage/esp32p4.md): the P4 target, its features, and its limits
- [Audio engine reference](audio_engine.md): the engine in full
- [Memory architecture](../hardware/memory.md): RAM, the execution window, free heap
- [Roadmap](../roadmap/README.md): status of the five-target platform
