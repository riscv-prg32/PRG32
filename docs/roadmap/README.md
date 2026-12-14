# PRG32 Roadmap

PRG32 is planned to grow from one console (ESP32-C6, with ESP32-C3 QEMU for the
desktop) into one platform with five targets that run the same cartridge bytes:

| Target | Execution | Status today |
|---|---|---|
| ESP32-C6 | Native RISC-V, resident firmware | Supported |
| ESP32-C3 QEMU | Native RISC-V in Espressif QEMU, same firmware | Supported |
| ESP32-P4 | Native RISC-V, same firmware | Supported since 2026-12-07 ([support status](../usage/esp32p4.md#support-status)) |
| PRG32-QT | Host engine (desktop, mobile, TV) | Supported by its own repository |
| PRG32-iOS | Host engine (iPhone, iPad) | Supported by its own repository |

The specification is the
[unified platform implementation plan](unified_platform_plan.md). Agents follow
the [unified platform rules](../agents/unified_platform.md). Progress and
evidence are tracked in [`evidence/`](../../evidence/README.md).

> [!IMPORTANT]
> Nothing on this page is a supported feature until its requirement is PASS in
> the [traceability matrix](../../evidence/traceability.md) or the target's
> support table lists it with its evidence. Do not document a planned feature
> as available anywhere else.
>
> **2026-12-07:** the ESP32-P4 was declared a supported target, built with the
> same-source approach (P4-01 and IN-01 PASS). What the support covers and
> what it does not cover yet (USB hubs, the Ethernet link, MIPI-DSI and PPA,
> microSD, the companion C6's firmware update, a QEMU P4 machine) is in
> the [ESP32-P4 support status](../usage/esp32p4.md#support-status). The P4
> parts of phases C to F below stay open where they say so.

## Status (2026-12-07)

| Phase | Scope | Status |
|---|---|---|
| Baseline freeze | Inventory, builds, tests, hashes | Done: [`baseline.json`](../../evidence/baseline.json) |
| A | Regression harness, HAL extraction | Done for ESP32-C6 and QEMU: [increments 1 to 6](#phase-a-progress); [exit record](#phase-a-exit) |
| B | ESP32-P4 bring-up | Done: the P4 is supported since 2026-12-07 ([support status](../usage/esp32p4.md#support-status)); history: [progress](#phase-b-progress) (board, build, native execution, Wi-Fi join with HTTP API and Store, ES8311 sound, Ethernet PHY, [completion checks](#phase-b-completion-checks)); backlight switch, Wi-Fi scores and multiplayer, Ethernet link, DSI, C6 firmware open |
| C | Graphics backends, scaling, PPA/DMA | Started: [increment 1](#phase-c-progress), the software reference for scaling, letterbox, and rotation, used by the QEMU panel; DSI, PPA, P4 display parts open |
| D | Portable audio engine, codec, MOD | Started: [increment 1](#phase-d-progress), the [engine inventory](../software/audio_engine.md) with golden vectors and one logical audio clock on every target (C6 music at its authored tempo); ES8311 output works on the P4 since Phase B; tempo timed on QEMU, a `pcb1` C6, and the P4; [increment 2](#phase-d-progress): one 22050 Hz engine rate with an output resampler (P4 at 16 kHz) and I2S underrun counters; increment 3: anti-aliasing filter and the SDK WAV import; increment 4: sample-accurate tracker and timed-note events, the same PCM at every buffer size; increment 5: 16-bit samples and interpolation (feature `audio_pcm16`); increment 6: music and SFX buses and counted voice losses (ABI 1.10, feature `audio_buses`), increments 1 to 6 checked on the C6 `pcb1` and the P4; increment 7: time-stamped cartridge calls at the first frame of their millisecond (ABI 1.11, feature `audio_schedule`); increment 8: 32 voices on the P4 and per-bus voice reserves (ABI 1.12, feature `audio_voices`); increment 9: PRG32's own 4-channel MOD player (ABI 1.13, feature `audio_mod`), run on QEMU, the C6 `pcb1`, and the P4; increment 10: samples of any length, 64-bit voice positions (finding 10, feature `audio_long_samples`, ABI unchanged), run on QEMU, the C6 `pcb1`, and the P4; increment 11: the P4's ES8311 at 48 kHz, a configurable P4 audio-task core (core 1), and audio-task CPU counters, measured on the P4 and the C6; increment 12: every MOD effect but `EFx` and modules of 1 to 32 channels (feature `audio_mod_extended`, ABI unchanged), and the `moddemo` cartridge; increment 13: a separate channel mix for the SFX bus (findings 4 and 9 avoidable, opt-in) and scheduled volume, pan and tempo calls (ABI 1.14, feature `audio_mix`), run on QEMU, the C6 `pcb1`, and the P4; [listening](#phase-d-progress) (2026-12-05): the P4 clean at 48 kHz; a C6 `pcb1` board buzzing from a hardware fault (its samples play clean elsewhere); a second `pcb1` board also plays one speaker only, with a steady hiss; increment 14: voice handles that reach only the sound they started and a defined sample lifetime with safe unload (ABI 1.15, feature `audio_handles`), run on QEMU, the C6 `pcb1`, and the P4; increment 15: the firmware renders the six legacy golden scenarios on the target and a host compares their SHA-256 with the golden vectors (`prg32 <target> audio-selftest`, ABI unchanged), 12 of 12 equal on QEMU, the C6 `pcb1`, and the P4; increment 16: the self-test renders every audio PCM vector (35 outputs, 37 on the P4: buses, scheduling, reserves, the per-bus mix, handles, both MOD songs, the Bach and Blackjack AUD0 tracks, the boards' cadence, the P4's 16 and 48 kHz output stage, 32 voices), all equal on QEMU, the C6 `pcb1`, and the P4; increment 17: a board stress test (`prg32 <target> audio-stress`: every voice busy, the scheduled queue full, the MOD player, bus and mix changes, under HTTP load), every limit met on the C6 `pcb1` and the P4 with 0 underruns, and on QEMU; increment 18: a 30-minute soak test with a stored cartridge, key presses over the new `POST /api/key`, and screenshot load (`prg32 <board> soak`), every limit met on the P4, and on the C6 `pcb1` all but one underrun under load (none without load); increment 19: `EFx`, the last MOD effect, with the inverted loop bytes kept in RAM (feature `audio_mod_invert_loop`, ABI unchanged) and a new self-test song |
| E | USB HID input | Started ([progress](#phase-e-progress)): USB HID game controllers on the P4; one joypad checked button by button on the board, others host-tested ([USB game controllers](../hardware/usb_gamepad.md)); increment 2 (2026-12-05): USB keyboards (the QEMU keys) and mice (movement as the stick axes, back to 0 when still) on the P4, a wired mouse and a wireless receiver's keyboard checked on the board ([USB keyboards and mice](../hardware/usb_keyboard_mouse.md)); increment 3 (2026-12-05): ABI 1.16 `prg32_read_key` (typed ASCII from the QEMU keyboard and USB keyboards) and `prg32_read_mouse` (USB mouse movement and buttons), checked on QEMU and with the wireless receiver's keyboard and mouse on the P4 ([typed keys](../software/abi.md#typed-keys), [mouse](../software/abi.md#mouse)); increment 4 (2026-12-06): USB input latency measured on the P4, decode p95 14-54 us, the wait for a game's read one frame ([input latency](../hardware/usb_keyboard_mouse.md#input-latency)); three separate devices BLOCKED (no hub support); increment 5 (2026-12-06): the device protocol's TYPE message types text for `prg32_read_key()` on every target, checked on QEMU and the P4 ([Type messages](../software/usb_protocol.md#type-messages)); increment 6 (2026-12-06): input arbitration, opposing directions cancel and one analog device drives both axes ([several sources](../software/framework_manual.md#several-sources-at-once)); increment 7 (2026-12-06): the input trace, one script of KEY and TYPE steps, the events a cartridge read and its game state, equal on QEMU, and on the P4 in two runs of four (a KEY press can split a frame between the register and the axes) ([Input Trace](../software/input_trace.md)); increment 8 (2026-12-06): one input snapshot per frame, so buttons and axes come from the same moment; the P4 then gave the expected trace six times out of six ([one snapshot per frame](../software/framework_manual.md#one-snapshot-per-frame)); increment 9 (2026-12-06): `POST /api/type`, typed text over HTTP with the TYPE rules, checked on the P4 and the C6 ([typed text](../software/api.md#typed-text)); increment 10 (2026-12-06): HTTP save export and delete, and `input-trace --url`; the expected trace on the C6 `pcb1` over HTTP (its first input trace) and on the P4 over HTTP and the device protocol ([over HTTP](../software/input_trace.md#over-http)); increment 11 (2026-12-06): USB hotplug counters, a guard for a device unplugged while it is opened, and `input-hotplug`; a joypad released at the unplug and back after the replug in three cycles of three on the P4 ([hotplug](../hardware/usb_keyboard_mouse.md#hotplug)); increment 12 (2026-12-06): Wi-Fi, the USB-UART bridge and the USB host loaded together on the P4 with `connectivity`, no error on any link and the joypad's input read by the cartridge ([Wi-Fi and USB together](../hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together)); increment 13 (2026-12-06): the receiver's keyboard passed the hotplug check, and Escape, Delete and Caps Lock read right through `prg32_read_key` with the new `input-keys` ([checking the keys](../hardware/usb_keyboard_mouse.md#checking-the-keys)); increment 14 (2026-12-06): the exit criterion, the same input trace and game state on all five targets (QEMU, the C6, the P4, PRG32-Qt and PRG32-iOS; the Qt and iOS work on open pull requests) ([five targets](../software/input_trace.md#five-targets)); increment 15 (2026-12-06): `input-mouse` and a mouse check cartridge; a wired mouse's moves, left and right buttons through `prg32_read_mouse()`, and the axes back at 0 about 50 ms after it stops, checked on the P4 ([checking the mouse](../hardware/usb_keyboard_mouse.md#checking-the-mouse)); BLE HID on the C6 measured as an opt-in build only (4% of the app partition left) and stopped, no BLE device at hand; increment 16 (2026-12-07): a failed USB transfer releases the interface's input and restarts it ([transfer errors](../hardware/usb_keyboard_mouse.md#transfer-errors)); the remaining keys, hubs, three devices at once open; Bluetooth and BLE input removed from the plan (2026-12-07, [below](#bluetooth-removed)) |
| F | Save/load ABI and `.prg32sav` | In progress: [increments 1 to 15](#phase-f-progress) done: ABI 1.9, export and import, (increment 3, 2026-12-06) the store on real flash of a C6 `pcb1` and the P4, with store counters, HTTP list and import, and 36 resets during compaction, every save old or new, and (increments 4 to 6) audio during a compaction: sector erases, the I2S interrupt kept running during flash operations, and deeper audio queues (C6 46 ms, P4 64 ms); no underrun in ten compactions on either board, and (increment 8, the store waiting for a full audio queue between flash operations) none in twenty compactions per board with no load, MODDemo, or every voice busy, and (increment 9, `save-matrix`) every directed save transfer between the QEMU ESP32-C3 and ESP32-C6 machines, the C6 `pcb1` and the P4, 12 of 12 equal; a real power cut BLOCKED (no switched supply); (increment 10, `save-wear`) the store's flash wear measured on both boards, its compaction rule exact, a save every frame wearing the region out in days, and (increment 11) a write equal to the stored save taken without a flash write, 199 of 200 equal 16 KiB writes skipped with no compaction on both boards, and (increment 12) a minimum of 1000 ms between a cartridge's changed writes of a slot (`PRG32_SAVE_ERR_BUSY`, feature bit `save_min_interval`, ABI 1.16 kept), and (increment 13) save data helpers that write a save field by field, little-endian with no padding (`prg32_save_data.h`, `prg32/save/fields.py`), and (increment 14) the boards' reset reason in `GET /api/runtime` and HELLO, named by `save-wear` and `soak`; increment 12's C6 restarts not reproduced; (increment 15) a store full to the byte can delete again (it could not, for good) and `save-limits` checks malformed imports, the quota, a full store and 64 saves on QEMU and both boards; Qt, iOS open |
| G | SDK, Construction Kit, Qt, iOS, Store integration | Not started |

Phases A, D (engine and golden vectors), E (shared mapping), and F can advance
on ESP32-C6, QEMU, and the hosts without P4 hardware. Since Phase B
increment 1 one P4 board is available for the P4 parts of C, D, and E.

## Baseline Findings

Recorded at commit `3ff460a` on `development-c6`; raw data in
[`evidence/baseline-2026-12-02/`](../../evidence/baseline-2026-12-02/).

1. **Builds.** The QEMU firmware and the ESP32-C6 `breadboard1` firmware build
   with ESP-IDF v5.4. `prg32_cart_exec` stays at `0x408023a0`.
2. **Tests.** 222 unit tests, 1 pre-existing failure: the PRG32 Python parity
   test against the sibling Construction Kit checkout, which is on an older
   branch. All cartridge CI checks pass. The QEMU smoke test, hardware, Qt, and
   iOS suites were not run.
3. **Instruction set.** The plan names RV32IMAC/ILP32. The SDK actually builds
   cartridges with `-march=rv32imc_zicsr_zifencei -mabi=ilp32`, and the QEMU
   target is an ESP32-C3, which has no `A` (atomic) extension. The common
   cartridge ISA is therefore RV32IMC plus Zicsr/Zifencei; atomics must stay out
   of portable cartridges. This must be confirmed for the ESP32-P4 cores before
   Phase B.
4. **Identical bytes.** The executable core of a cartridge is already
   byte-identical for ESP32-C6 and QEMU (for example
   `poing-esp32c6-core.prg32` and `poing-qemu-core.prg32`). The Store packages
   differ only in their META block (`architecture`, `display`, `target`). One
   SHA-256 on all five targets needs a target-neutral package or architecture
   string, coordinated with CartridgeStore
   ([consistency rules](../agents/cartridge_store_consistency.md)).
5. **Logical display.** 320x200 game area, 256-entry RGB565 palette, inside a
   320x240 panel (`components/prg32/include/prg32.h`).
6. **Audio.** `AUD0` asset magic; QEMU runs 8 voices, mono, 22050 Hz.
7. **Persistence.** No save ABI exists. Only scores have storage (the `scores`
   NVS partition).
8. **Prior P4 work.** A local, unpushed `development-p4` branch holds an older
   P4 profile prototype on a previous repository layout. It is reference
   material, not a base to merge.

## Phase A Progress

**Increment 1 (2026-12-02)**, evidence in
[`evidence/phase-a-2026-12-02/`](../../evidence/phase-a-2026-12-02/):

- [Golden vectors](../software/golden_vectors.md): host harnesses run the
  real audio engine (PCM from the default instrument, PCM samples, and the Bach
  demo and Blackjack `AUD0` tracks, mono and stereo), the sprite and tile
  renderers (three 320x200 frames), and the QEMU key decoder (a 2.6 s key
  trace across the 32-bit clock wrap). 14 vectors recorded.
- [ABI freeze](../software/golden_vectors.md#abi-freeze): ABI 1.8 entries,
  hashes, constants, and RV32 layouts of the cartridge headers and the ABI
  table.
- [Platform primitives](../software/platform_port.md): `prg32_port.c` now holds
  the instruction sync after a cartridge copy (was an inline `fence.i` in the
  loader), the ABI clock `prg32_ticks_ms` (was duplicated in both display
  backends), and a build capability descriptor printed at boot.
- Audio engine/platform split: the default instrument, the engine state
  reset, and the master, channel volume, and pan setters moved unchanged from
  the audio task file `audio.c` to `audio_assets.c` and `audio_mixer.c`. The
  same PCM vectors rendered from the baseline sources were byte-identical.
- QEMU smoke test passes; ESP32-C6 `breadboard1` builds; the legacy window
  address `0x408023a0` and the IRAM/DRAM sizes did not change.

**Increment 2 (2026-12-02)**, evidence in
[`evidence/phase-a-inc2-2026-12-02/`](../../evidence/phase-a-inc2-2026-12-02/):

- [Golden display vectors](../software/golden_vectors.md): both display
  backends are built on the host and read back as whole 320x240 panels for
  five scenes, plus their default palettes. 26 vectors in all.
- The font, the dirty-rectangle tracker, and the colour cube moved from both
  backends into `prg32_gfx_common.c`/`.h` ([display backends](../software/platform_port.md#one-framebuffer)).
  All 26 vectors were unchanged; QEMU smoke passes; the C6 `breadboard1`
  build keeps `0x408023a0`, and RAM and `.rodata` did not change.

**Increment 3 (2026-12-02)**, evidence in
[`evidence/phase-a-inc3-2026-12-02/`](../../evidence/phase-a-inc3-2026-12-02/):

- [Golden controller traces](../software/golden_vectors.md): the real
  controller, input, and joystick sources run on the host for QEMU,
  `breadboard1`, `breadboard2` (analog stick), and `pcb1`, each with the
  `sdkconfig.h` its firmware build would generate. 30 vectors in all.
- The remote key hold rule, axis scaling with dead zone, direction
  hysteresis, and the digital axis moved into `prg32_input_common.c`/`.h`
  ([input rules](../software/platform_port.md#input-rules)), ready for the
  Phase E HID sources. All 30 vectors were unchanged; QEMU smoke passes; the
  C6 `breadboard1` build keeps `0x408023a0` (flash -22 bytes, `.bss` +8).

**Increment 4 (2026-12-03)**, evidence in
[`evidence/phase-a-inc4-2026-12-03/`](../../evidence/phase-a-inc4-2026-12-03/checks.txt):

- [Golden cartridge storage trace](../software/golden_vectors.md): the real
  cartridge runtime runs on the host over RAM-backed flash and NVS, with
  injected faults; the trace records every result, error text, and flash and
  NVS call. Recorded on the unchanged sources: 31 vectors in all.
- [Storage HAL](../software/platform_port.md#storage-prg32_storage):
  `prg32_storage.c`/`.h` now hold the cartridge slot partitions and the
  settings store; `prg32_cart.c` no longer names `esp_partition` or NVS. All
  31 vectors were unchanged; QEMU smoke passes on the ESP32-C3 and ESP32-C6
  machines; the C6 `breadboard1` build keeps `0x408023a0` (flash +384 bytes,
  the storage calls being out of line now).

**Found while doing it** (recorded, not changed):

1. The graphics primitives (clear, pixel, rect, text, palette, bands) are
   implemented twice, once in each display backend. This is the main ARCH-01
   gap and the next increment: one common logical framebuffer with the
   backends reduced to present and panel control. The golden harness covers
   sprites and tiles but not those primitives yet.
   **Resolved in increment 5:** `prg32_framebuffer.c`.
2. The ESP32-C6 audio task steps the tracker by elapsed wall-clock
   milliseconds and drops the sub-millisecond remainder of every step, while
   QEMU steps exactly 20 ms per 441-frame buffer. Music tempo can therefore
   differ between the two targets; the size of the effect has not been
   measured. The deterministic logical audio clock belongs to Phase D.
   **Resolved in Phase D increment 1:** every target steps by the frames it
   renders; the host model put the old C6 tempo at 86%.
3. (Increment 2) The two display backends do not draw the same image.
   ESP32-C6 stores an 8-bit indexed game framebuffer, so RGB565 colours off
   the palette are quantized and palette edits recolour pixels already drawn;
   QEMU stores RGB565 exactly, has black palette entries 8..15, and honours
   fullscreen. One common logical framebuffer (ARCH-01, GFX-01) means picking
   one behaviour for all targets, which changes what existing cartridges show
   on the other (COMP-01). **Decision needed** before that step; the
   measured differences are in [display backends](../software/platform_port.md#one-framebuffer).
   **Resolved in increment 5:** the ESP32-C6 behaviour was chosen for every
   target.
4. (Increment 3) `prg32_input_wait_released()` prints two console lines
   every 25 ms while it waits for a release (leftover `printf` tracing in
   `prg32_input.c`).
5. (Increment 3) Espressif QEMU `esp-develop`, built from source, has
   `esp32c6` and `esp32p4` machines (the prebuilt release has only `esp32c3`).
   The ESP32-C6 firmware boots there but stops in display setup: the
   `esp32c6` machine has no GP-SPI2, the ILI9341 bus, so the first panel
   transfer never completes. The P4 machine cannot be tried until a P4 build
   exists. Details in
   [`qemu_esp32c6_boot.txt`](../../evidence/phase-a-inc3-2026-12-02/qemu_esp32c6_boot.txt).
   **Resolved for the ESP32-C6 (2026-12-03):** a QEMU build of the ESP32-C6
   firmware runs on that machine with a PRG32 patch to QEMU (virtual RGB panel,
   UART receive timeout); see [ESP32-C6 machine](../usage/qemu.md#esp32-c6-machine)
   and [`evidence/qemu-c6-2026-12-03/`](../../evidence/qemu-c6-2026-12-03/checks.txt).
   The ESP32-P4 stays blocked: besides the Phase B P4 target, a QEMU P4 build
   needs a display and I2S on that machine (it has neither) and the
   cartridge-window cache sync checked there.
6. `ESC O` is an SS3 prefix in the QEMU key decoder: without a following
   letter it produces nothing, unlike a lone `ESC` (B).
7. (Increment 4) Erasing the default slot leaves the saved default in NVS:
   `prg32_cart_erase_slot()` asks `prg32_cart_default_slot()`, which already
   answers -1 for an empty slot, so the key is never erased. The next
   cartridge stored in that slot becomes the boot default again.
8. (Increment 4) A streamed upload whose final check fails (payload CRC, or
   the flash mapping) stays in its slot, and the slot then counts as stored
   (stored count, slot info, `select_stored`), because the stored-slot test
   reads the header only. The Phase F atomic commit and recovery should cover
   cartridge slots too.
9. (Increment 4) Rewriting the slot of the loaded cartridge stops its audio,
   but slot info for the running cartridge still shows the old name and
   sizes as stored until another load. Installing with `persist` into a slot
   without a partition loads the cartridge and switches to that slot while
   reporting the failure. `stream_begin` with size 0 reports "cartridge is
   larger than ... partition".

Findings 7 to 9 are fixed in increment 5.

**Increment 5 (2026-12-03)**, evidence in
[`evidence/phase-a-inc5-2026-12-03/`](../../evidence/phase-a-inc5-2026-12-03/checks.txt):

- [One framebuffer](../software/platform_port.md#one-framebuffer) (findings 1
  and 3): `prg32_framebuffer.c` holds the 320x200 indexed framebuffer, the
  palette, the bands, and every graphics ABI call for all targets; the
  ILI9341 and QEMU files are panel drivers with two functions. The ESP32-C6
  behaviour was kept, so the ILI9341 vectors are unchanged and the 6 QEMU
  display vectors were re-recorded: QEMU now gives the same bytes as the
  ILI9341. On QEMU, cartridges see palette quantization, system colours in
  entries 8..15, and fullscreen ignored, as on the boards (COMP-01). The QEMU
  ESP32-C3 machine has 64,000 bytes less heap (74,364 free at boot).
- Storage fixes (findings 7 to 9), each in the re-recorded
  `cart_storage.txt`: erasing a slot erases its saved default; a streamed
  upload writes the image magic only after the final check passes and erases
  the slot when it fails, so a partial or failed upload reads as empty;
  rewriting or erasing the running cartridge's slot marks it as no longer
  stored; `install` with `persist` checks the slot before loading anything;
  `stream_begin` reports "too small" for an image shorter than a header.

**Found while doing it:** firmware screens laid out in 320x240 (splash,
setup, system, Wi-Fi) are clipped to the 320x200 viewport on every target
now, as they already were on the boards. Taking them back to the full panel
needs a framebuffer mode for firmware screens, not a cartridge change.

**Increment 6 (2026-12-03)**, evidence in
[`evidence/phase-a-inc6-2026-12-03/`](../../evidence/phase-a-inc6-2026-12-03/checks.txt):

- [Settings store](../software/platform_port.md#storage-prg32_storage):
  `prg32_settings.c`/`.h` now hold every NVS call of the firmware (u8, u16,
  text, and byte values; the `scores` store). The bands, scores, analog stick
  calibration, multiplayer, Store, system, and Wi-Fi code moved onto it call
  for call, keeping every namespace, key, and type. The controller and
  cartridge golden vectors (35) are unchanged. On an ESP32-C6 `pcb1` board,
  firmware with the change read back the Wi-Fi network that release v1.8.1
  had stored and joined it.
- [Platform primitives](../software/platform_port.md) for the rest of the
  plan's list: executable memory (`prg32_port_exec_check`, shown in the boot
  capability line; `prg32_port_exec_prepare` before a load), a cross-core
  critical section (`prg32_port_lock`, now used by the remote keys, the
  cartridge takeover count, and the metrics queue), and DMA buffers with
  their cache sync (called around the ILI9341 SPI transfers). All do nothing
  new on ESP32-C6 and QEMU.
- COMP-02: `tests/test_common_isa.py` keeps every SDK `-march`/`-mabi`
  default on `rv32imc_zicsr_zifencei`/`ilp32`.
- The `pcb1` build keeps `prg32_cart_exec` at `0x408023a0` and its RAM use;
  QEMU smoke passes on the ESP32-C3 and ESP32-C6 machines.

**Found while doing it:**

10. Removing the leftover tracing of finding 4 made the QEMU ESP32-C3
    firmware stop answering the device protocol after booting a flash image
    that a failed run had left (3 of 3 boots; with the four `printf` lines
    back, 2 of 2 answer, as does the unchanged firmware). The lines only add
    delay, so they hide a timing race between the setup screen and the
    protocol task. They were put back and finding 4 stays open until that
    race is understood. A later probe narrowed it: the unchanged firmware
    (6becc15), booted on a fresh image with no host input for 10 s, also
    freezes in 3 of 10 boots, about 3 s after reset (tick near 3025, CPU
    idling in `vPortYield`, interrupts enabled, nothing pending). The hang
    is therefore older than Phase A and does not depend on the host; it
    shows up as an intermittent `prg32 test` HELLO timeout. A rerun passes.
11. The `pcb1` profile puts P1 DOWN on GPIO13, the native USB D+ line, so a
    `pcb1` board has no device protocol, USB console, or esptool connection
    once the firmware runs (as [pcb1](../hardware/profiles/pcb1.md) warns).
    Board checks used the UART connector's console. Flashing works over that
    connector's USB-UART bridge too: esptool's automatic reset puts the board
    in download mode, with no BOOT or RESET press.

### Phase A Exit

Exit criterion: no unexplained baseline regression, and the original commands
work. Recorded in
[`evidence/phase-a-inc6-2026-12-03/checks.txt`](../../evidence/phase-a-inc6-2026-12-03/checks.txt):

| Item of the plan | Where |
|---|---|
| Fixtures: ABI offsets and signatures | [ABI freeze](../software/golden_vectors.md#abi-freeze) (increment 1) |
| Fixtures: framebuffer hashes | Sprite/tile and display vectors (increments 1, 2, 5) |
| Fixtures: input traces | Controller traces per profile, QEMU key trace (increments 1, 3) |
| Fixtures: `AUD0` output | Default instrument, PCM, Bach demo and Blackjack tracks (increment 1) |
| Fixtures: service behaviour | Cartridge storage trace (increment 4), save and save transfer traces (Phase F), device protocol and multiplayer wire unit tests, QEMU smoke |
| HAL interfaces, C6 and QEMU as defaults | Display drivers under one framebuffer, input rules, storage and settings, audio engine/platform split |
| Platform primitives | Executable memory, cache maintenance, synchronization, clocks, DMA (`prg32_port`) |
| Scheduler semantics kept | No task, priority, or timing change |
| Each extraction tested on the original targets | Golden vectors, QEMU smoke on both machines, `breadboard1`/`pcb1` builds; the board boot of increment 6 |
| Original commands | `prg32 esp32c6 build`, `prg32 qemu build`, `prg32 test`, the CI cartridge checks |

Explained, not regressions: the QEMU display change of increment 5 (a
decision, recorded above); the Construction Kit parity test, failing since the
baseline because the sibling checkout is older. Still open and not part of the
exit criterion: findings 2 (Phase D), 4 and 10; hardware runs of every
pin profile; the Qt and iOS hosts (Phase G).

## Phase B Progress

**Increment 1 (2026-12-03)**, evidence in
[`evidence/phase-b-inc1-2026-12-03/`](../../evidence/phase-b-inc1-2026-12-03/checks.txt):

- **Board.** Waveshare ESP32-P4-Module DEV-KIT: ESP32-P4 chip revision v1.3
  (ROM `esp32p4-eco2`), 16 MB flash (manufacturer `c8`, device `4018`),
  40 MHz crystal, 360 MHz CPU, two cores, ESP-IDF v5.4. The USB-UART bridge
  is a WCH CH343 (`1a86:55d3`) on UART0. PSRAM was not enabled then (enabled on
  2026-12-13, [PSRAM on the ESP32-P4](../hardware/memory.md#psram-on-the-esp32-p4)).
  Since 2026-12-14 every target builds with ESP-IDF v5.5.6, which needs the
  P4 firmware built for chip revisions below 3.0
  ([chip revision](../usage/esp32p4.md#chip-revision)).
- **Pin and resource matrix** in [`p4devkit1_ili9341`](../hardware/profiles/p4devkit1_ili9341.md):
  ILI9341 on SPI2, analog joystick on ADC1, four buttons, ES8311 on I2C0 and
  I2S with MCLK, optional MAX98357A, UART0 for console and protocol. The
  pins are the wiring the user supplied, checked by the firmware on the board
  (finding 9).
- **Build.** The same tree and ESP-IDF project, target `esp32p4`, into
  `build-esp32p4/` (`profiles/sdkconfig.defaults.esp32p4`,
  `profiles/sdkconfig.pins.p4devkit1_ili9341`). The C6 and QEMU builds are kept and
  refuse the P4 profile; the P4 build refuses the C6 profiles.
- **Platform primitives** ([platform port](../software/platform_port.md)):
  instruction sync writes back the data cache and invalidates the instruction
  cache over whole 128-byte lines; DMA buffers are line-aligned and synced;
  the execution window is in `.bss` (finding 2).
- **Audio.** ES8311 codec output (`CONFIG_PRG32_AUDIO_ES8311`, default on the
  P4) at 16 kHz with MCLK 256 x fs; the MAX98357A stays an option
  ([audio](../hardware/audio.md#esp32-p4-es8311-codec)).
- **CLI** ([ESP32-P4](../usage/esp32p4.md)): `esp32p4 build`, `flash`,
  `ports`, `upload`, `run`, `key`, and `save-*`.
- **On the board:** the portable cartridges `poing`, `devicedemo`,
  `bachdemo`, `blackjack`, and `performancetest`, built once for the
  ESP32-C6, ran natively; 25 hot replacements in a row (upload and run, two
  slots) with no reset; four malformed images refused with the device still
  answering; `save_data` saves survived a hard reset. This also confirms the
  common ISA (`rv32imc_zicsr_zifencei`, baseline finding 3) on the P4 cores
  for these cartridges.
- **Regressions:** the `pcb1` build keeps `prg32_cart_exec` at `0x408023a0`
  (text +26 bytes, data +8 bytes); QEMU smoke passes on the ESP32-C3 and
  ESP32-C6 machines (the C3 run after two finding-10 failures); the unit
  tests (but the Construction Kit parity test, failing since the baseline),
  golden vectors, and the ABI freeze pass.

**Found while doing it:**

1. **SPI clock.** The P4 SPI master's default clock source is the 40 MHz
   crystal, so 20 MHz is the highest display clock; 27 MHz fails with
   `invalid sclk speed`. A faster clock needs the PLL source (Phase C).
2. **Execution window.** The P4 IRAM text region ends at the RAM the
   bootloader reserves, so the 128 KiB window does not fit there (the link
   fails). It is in `.bss` at `0x4ff40000`, executable because
   `CONFIG_ESP_SYSTEM_PMP_IDRAM_SPLIT` is off. Legacy absolute-import
   cartridges, bound to `0x408023a0`, cannot run on the P4; portable ones
   can.
3. **No START button.** The board has none, and the firmware halted at boot
   without one. `CONFIG_PRG32_START_BUTTON_REQUIRED` (default `y`, `n` in
   `p4devkit1_ili9341`) keeps the check for every other profile.
4. **No network.** The P4 has no radio; in increment 1, Wi-Fi, SoftAP
   upload, the Store, scores, and multiplayer were off (`PRG32_WIFI_ENABLE`
   0, offline multiplayer stub), and uploads used the device protocol over
   UART0. Finding 11 turns the network on.
5. **Serial line state.** Setting DTR and RTS one after the other resets the
   board through the CH343 bridge (it looked like a firmware reboot). The
   PRG32 tools keep the operating system's line state, as the
   [device protocol rules](../agents/device_protocol_consistency.md) require.
6. **Golden vectors.** The controller harness assumes the ESP32-C6 mapping of
   ADC channel = GPIO and scans GPIO 0 to 30, so no `p4devkit1_ili9341` controller
   trace was recorded; the other vectors are unchanged.
7. **`dependencies.lock`.** The one lock file records the ESP32-C6 solve.
   `espressif/es8311` is P4-only (a rule in
   `components/prg32_audio/idf_component.yml`), so only `manifest_hash`
   changes; a P4 or QEMU build rewrites the lock and it must be restored
   before committing (as in the [QEMU C6 note](../../evidence/qemu-c6-2026-12-03/checks.txt)).
8. **Earlier P4 firmware.** The board held an older `prg32_p4` prototype
   (version `0.1.0-p4`). The whole 16 MB flash was read back before the
   first flash (SHA-256 in the evidence), and the slot and save region
   `0x210000`..`0x3B0000` was erased.
9. **Pin source.** The [unified platform rules](../agents/unified_platform.md#hardware-claims)
   ask for pins from the manufacturer schematic. These came from the user's
   wiring and were checked by the firmware (codec on I2C, ADC, GPIO, UART);
   a check against the Waveshare schematic and a person confirming the
   panel image and the speaker are still open.

10. **Setup menus (2026-12-03, after increment 1).** **SETUP > WIFI SETUP**
    did nothing on the P4 (and on QEMU): builds without Wi-Fi compiled the
    screen as an empty function. It now shows that Wi-Fi is not available,
    with BACK. Every setup menu now lists BACK as a choice. The key hints that
    setup screens draw at y=204..228 are not shown on any target since Phase A
    increment 5 (drawing stays in the 320x200 game area), so the BACK rows are
    also the only visible way back for a new player; moving the hints is open
    ([evidence](../../evidence/setup-back-2026-12-03/checks.txt)).

11. **Wi-Fi through the ESP32-C6 (2026-12-03).** The DEV-KIT's ESP32-C6
    companion answers over SDIO with the `esp_hosted` defaults (slot 1,
    GPIO 14 to 19, reset 54). The P4 build now includes `esp_hosted` and
    `esp_wifi_remote`, and `PRG32_WIFI_ENABLE`, SoftAP upload, and the
    multiplayer transport are on, as on the ESP32-C6. With 20 SDIO buffers
    per queue (the default) the firmware boot-looped before `app_main`
    (FreeRTOS refused a task stack outside internal RAM; cause not traced
    further); 5 per queue boots. On the board: the link, the C6 identified,
    scans of 6 networks from **SETUP > WIFI SETUP**, every BACK of the Wi-Fi
    screens, and a cartridge run with the link up. Not tried: joining a
    network, the SoftAP upload page, Store, scores, multiplayer. The C6 runs
    its factory ESP-Hosted firmware, which reports version 0.0.0 and gets an
    upgrade warning ([evidence](../../evidence/p4-wifi-hosted-2026-12-03/checks.txt)).

### Phase B Completion Checks

On 2026-12-03 ([evidence](../../evidence/phase-b-completion-2026-12-03/checks.txt))
each item of the Phase B task list was checked. The **exit criterion is met**:
portable cartridges run natively on the P4, and the ESP32-C6 and QEMU
regressions pass. The task list is not finished:

| Task | State |
|---|---|
| Manufacturer data, revision, flash | Done (increment 1); pins checked against Waveshare's GPIO table, not the schematic PDF |
| PSRAM | 32 MB, memory test passes in a probe; enabled on 2026-12-13 as a separate heap for transfer buffers and Wi-Fi/lwIP ([PSRAM on the ESP32-P4](../hardware/memory.md#psram-on-the-esp32-p4)) |
| Pin and resource matrix | Done in [`p4devkit1_ili9341`](../hardware/profiles/p4devkit1_ili9341.md#board-resource-matrix); GPIO6 is both the LCD CS and the C6's GPIO2 line |
| Display | Picture confirmed by eye; 27 MHz from the system PLL; flicker traced to the GPIO-powered backlight (finding 13) |
| Codec | Sound clean by ear after moving I2S to the audio PLL (finding 12) |
| DSI panel, USB role routing, microSD | No panel attached: NOT RUN. USB host used since Phase E. microSD support built on 2026-12-13 ([microSD card](../hardware/sd_card.md)); not run with a card: NOT RUN |
| Stack alignment | FreeRTOS gives 16-byte aligned task stacks; cartridge entries are ordinary C calls from the main task |
| Relocation bounds | No relocation: cartridges are position-independent; header, sizes, and entry offsets are bounds-checked, and each call checks the entry pointer |
| Multicore | Cartridges run only in the main task (CPU0); every entry call holds the cartridge lock that a replacement takes on any core; the cache sync invalidates both cores' instruction caches |
| Quiesce before release | Replacement waits for the running call (lock), leaves the perf suite and multiplayer; audio assets, display DMA, and input never point into the execution window |
| ESP-Hosted Wi-Fi | Scans; joins a stored network at boot; HTTP API and Store browse and install work ([evidence](../../evidence/p4-wifi-join-2026-12-04/checks.txt)); scores, multiplayer, SoftAP page NOT RUN |
| Ethernet | `prg32_ethernet.c`: PHY answers, driver starts; no cable, so link and services NOT RUN |
| Dependencies and C6 firmware | `esp_hosted` and `esp_wifi_remote` pinned by range and lock; the C6 keeps factory firmware 0.0.0 (update postponed) |
| CI | `esp-idf-p4-build` job added |

12. **Codec clock (2026-12-03).** The ES8311 sound was noisy and distorted.
    I2S on the P4 defaults to the 40 MHz crystal, so MCLK (4.096 MHz, 256 x
    16 kHz) came from a fractional divider. With the ES8311 selected, chips
    with an audio PLL now take the I2S clock from it, and the sound was clean
    by ear ([evidence](../../evidence/phase-b-completion-2026-12-03/checks.txt)).

13. **Display flicker (2026-12-04).** Next to an ESP32-C6 the P4 panel
    flickered, a static screen included. The SPI clock now comes from the
    system PLL, so the P4 runs the C6's 27 MHz (the crystal source stops at
    20 MHz, finding 1); that shortened frames but did not cure it. The cause
    was the backlight LED powered from a GPIO (GPIO26, then GPIO1): on 3V3 it
    was steady. The profile uses GPIO1 through a switch from 3V3, not yet
    tried ([evidence](../../evidence/p4-display-flicker-2026-12-04/checks.txt)).

**Next increments:** try the switched backlight on GPIO1; run scores
and multiplayer over the C6; a C6
coprocessor firmware matching the host version; an Ethernet link with a cable;
a P4 controller golden trace; an `esp32p4` architecture string coordinated with CartridgeStore
([Store rules](../agents/cartridge_store_consistency.md)).

## Phase C Progress

**Increment 1 (2026-12-04)**, evidence in
[`evidence/phase-c-inc1-2026-12-04/`](../../evidence/phase-c-inc1-2026-12-04/checks.txt):

- [Display presentation](../software/display_presentation.md):
  `prg32_present.c` lays the 320x240 console image onto a panel of any size,
  with integer (default), aspect-fit, or stretch scaling, a letterbox colour,
  and rotation by 0, 90, 180, or 270 degrees; nearest neighbour, integers
  only, with counters of the work done. It copies pixels already converted
  through the palette, so the logical framebuffer is unchanged.
- The QEMU panel driver uses it when a build sets another panel size
  (`CONFIG_PRG32_QEMU_PANEL_WIDTH`/`_HEIGHT`, up to QEMU's 800x600) or a
  rotation; the default 320x240 window takes the identity path, as before.
  The options exist only for backends that set `PRG32_DISPLAY_SCALER`
  (checked by Kconfig); the ILI9341 keeps its 320x240 strips.
- Golden vectors (59, from 35; none of the 35 changed): the presentation
  harness on 13 console panels and an odd 7x5 image on 5 odd panels in every
  mode and rotation, with checks (identity equals the logical image, dirty
  rectangles equal a whole redraw, letterbox and nearest-neighbour pixels,
  invalid configurations refused); and an 800x600 QEMU driver build whose
  logical frames must equal those of the other builds.

**Not done in this increment:** a DSI backend (no DSI panel attached, so no
verified panel timing: BLOCKED); PPA and its A/B counters (needs a scaled P4
panel); vsync and buffer ownership (the QEMU panel copy waits for its own
completion; a DSI frame buffer will need them); a P4 display check. Physical
rotation of an ILI9341 stays MADCTL.

## Phase D Progress

**Increment 1 (2026-12-04)**, evidence in
[`evidence/phase-d-inc1-2026-12-04/`](../../evidence/phase-d-inc1-2026-12-04/checks.txt):

- Inventory of the legacy engine as a specification,
  [audio engine reference](../software/audio_engine.md): per-target rates and
  buffers, every fixed-point step (PCM conversion, Q10 pitch, Q16 phase, the
  noise LFSR and its seed, envelope timing, filter, gains, pan law, saturation,
  rounding), voice and tracker rules, `AUD0` validation, and eight findings
  kept as they are (silent voice stealing and drops among them).
- [Logical audio clock](../software/audio_engine.md#logical-audio-clock):
  `prg32_audio_render()` in `audio_mixer.c` advances engine time by the frames
  rendered, with the remainder carried, then steps and mixes; the QEMU task and
  the I2S task both call it. The ESP32-C6 and ESP32-P4 now play tracks and
  timed notes at the authored tempo (before: sub-millisecond rest dropped per
  buffer, about 86% tempo on the C6). QEMU's PCM is unchanged.
- Golden vectors 71, from 59 (none of the 59 changed): synth, voices,
  tracker, and sample-edge scenarios in mono and stereo; `audio_engine.txt`
  with call results and damaged `AUD0` fields; the Bach track in the C6 and P4
  cadences with `audio_clock.txt`, checked against QEMU (largest event
  difference 19.0 ms and 16.0 ms; limit one QEMU buffer). The harness is clean
  under AddressSanitizer and UBSan after the PCM conversion became a multiply.

**Not done in this increment:** the common engine (16-bit PCM,
interpolation, buses, sample-accurate scheduling, handles, queue-full
behaviour), one logical sample rate with resampling (the P4 still renders at
16 kHz, finding 7 of the reference), underrun counters, MOD (licence not
chosen), WAV import, the Qt and iOS engines, and listening to the boards.

**Increment 1 on the boards (2026-12-04)**, evidence in
[`board_checks.txt`](../../evidence/phase-d-inc1-2026-12-04/board_checks.txt):

- A 20.000 s probe track timed on QEMU (19.976 to 19.994 s), an ESP32-C6
  `pcb1` board (19.995 to 19.999 s; 23.200 s before the change), and the
  ESP32-P4 in bring-up (19.988 to 19.994 s; 20.837 s before).
- Loader fix: running the loaded slot a second time stopped the C6 with a
  cache error in the tracker. `prg32_cart_load_stored()` mapped the slot
  before releasing its old view, and ESP-IDF hands back the existing view
  with a handle that owns nothing, so the release unmapped the new
  cartridge's audio. It now releases first. The cartridge harness models map
  ownership and has a scenario for it (`cart_storage.txt`).
- The QEMU smoke test still stalls intermittently, as before Phase D (base
  3ed7ff3 failed 3 of 6 runs of a smoke-like loop): the emulator stops
  delivering the yield interrupt, the freeze described under
  [multiplayer](../software/multiplayer_protocol.md). Rerun it before blaming a
  change. **Cause found on 2026-12-04:** the Espressif QEMU release that
  ESP-IDF v5.4 installs loses interrupts. The smoke test now refuses it and
  names the release to install ([QEMU release](../usage/qemu.md#2-qemu-release),
  [evidence](../../evidence/qemu-smoke-2026-12-04/checks.txt)).

**Increment 2 (2026-12-04)**, evidence in
[`evidence/phase-d-inc2-2026-12-04/`](../../evidence/phase-d-inc2-2026-12-04/checks.txt):

- One engine rate: the engine mixes at 22050 Hz on every target
  (`PRG32_AUDIO_ENGINE_RATE`); `CONFIG_PRG32_AUDIO_SAMPLE_RATE` is now the
  physical output rate. The
  [output stage](../software/audio_engine.md#output-stage)
  `prg32_audio_render_output()` passes the engine through where the rates are
  equal (QEMU, ESP32-C6: PCM unchanged) and otherwise resamples 128-frame
  engine blocks by linear interpolation at exact rational positions (the
  ESP32-P4's ES8311 at 16 kHz). Finding 7 of the reference is resolved: the P4
  renders the same engine PCM as the C6.
- Counters: `prg32_audio_get_stats()` with the engine frames rendered, the
  I2S buffers written, and DMA underruns (I2S queue-overflow callback), shown
  in `/api/runtime` as `audio`; the boot capability line ends with
  `engine=22050`.
- Golden: the P4 vector is now the output stage at 16 kHz; every output sample
  at 16 kHz mono and stereo, 8 kHz, and 44.1 kHz equals a reference resampler
  written from the formula; 71 vectors, only the P4 vector and
  `audio_clock.txt` changed.

**Not done in increment 2:** an anti-aliasing filter (content above 8 kHz folds
back at 16 kHz; added in increment 3), listening to the P4 output, and reading
the underrun counters on a board while it plays: the firmware was built for
both boards, not flashed.

**Increment 3 (2026-12-04)**, evidence in
[`evidence/phase-d-inc3-2026-12-04/`](../../evidence/phase-d-inc3-2026-12-04/checks.txt):

- [Anti-aliasing filter](../software/audio_engine.md#anti-aliasing-filter):
  below the engine rate the output stage low-pass filters every engine frame
  (47-tap Kaiser filters in Q15 for the 8000, 11025, and 16000 Hz bands, 64-bit
  sum, generated by `tools/prg32_audio_fir.py`) before it resamples. QEMU and
  the C6 are unchanged; the P4 vector changed. The harness checks every output
  sample against a separate direct convolution.
- [SDK WAV import](../tools/audio.md#wav-import): `tools/wav2prg32sample.py`
  reads integer and float WAVs of any width the format allows in practice
  (8 to 32 bits, float 32/64, extensible headers), mixes the channels down,
  changes the rate band-limited, rounds to 8 bits, and takes the base note and
  forward loop from the `smpl` chunk. `prg32audio_pack.py` packs
  `{"wav": ...}` samples with it, and `prg32_audio_convert.py` uses it too.
  Raw `"file"` samples pack byte for byte as before.

**Not done in increment 3:** listening to the filtered P4 output and the
underrun counters on a board (no board available); the common engine; MOD;
the Qt and iOS engines.

**Increment 4 (2026-12-04)**, evidence in
[`evidence/phase-d-inc4-2026-12-04/`](../../evidence/phase-d-inc4-2026-12-04/checks.txt):

- [Sample-accurate events](../software/audio_engine.md#logical-audio-clock):
  while a track plays or a timed note waits, `prg32_audio_render()` mixes up
  to each millisecond boundary, then steps the tracker and the timed notes.
  An event acts from the first frame of its millisecond, where it used to run
  at the start of its buffer, up to 20 ms early on QEMU.
- The same engine PCM at every buffer size. The harness renders the Bach
  track one frame at a time and in 441-, 128-, and 97-frame buffers, and
  0 samples differ in 220,500 frames. All 339 events match a schedule
  computed separately from the tracker rules. This replaces increment 1's
  21 ms tolerance between QEMU and the board cadence (measured 19.0 ms).
- Golden: 13 of 71 vectors changed, every one with a track or a timed note.
  Synth, sample, and output-rate vectors without timing are unchanged. Two
  mutations of the step (a boundary one frame late, stepping before mixing)
  both stop the harness.

**Not done in increment 4:** time-stamped cartridge calls (a note a cartridge
plays still starts at the next piece the audio task mixes); the cost of the
extra mix pieces on a board (not measured: no board available); listening;
the rest of the common engine; MOD; the Qt and iOS engines, which must make
the same split to render the same PCM.

**Increment 5 (2026-12-04)**, evidence in
[`evidence/phase-d-inc5-2026-12-04/`](../../evidence/phase-d-inc5-2026-12-04/checks.txt):

- [16-bit samples and interpolation](../software/audio_engine.md#16-bit-samples-and-interpolation):
  sample flag bit 1 marks signed 16-bit little-endian data, bit 2 linear
  interpolation (Q15 weight, no 64-bit multiply), for 8-bit and 16-bit
  samples. Samples without them play as before: no existing golden vector
  changed; three were added (74).
- Feature `PRG32_FEATURE_AUDIO_PCM16` (`1 << 10`), without new ABI entries
  (ABI 1.9, same hash). `cartridge build` requires it for an AUDIO block with
  a 16-bit sample, so older firmware refuses the cartridge instead of playing
  noise.
- Tools: `wav2prg32sample.py --bits 16`; `"bits": 16` and
  `"interpolate": true` in `prg32audio_pack.py`
  ([16-bit samples](../tools/audio.md#16-bit-samples)).
- Checks: seven single-voice cases equal a reference frame by frame, and the
  loader counts two bytes per sample. Three mutations stop the harness.
  Tool tests are in `tests/test_prg32_audio_pcm16.py`.

**Not done in increment 5:** a 16-bit sample in a shipped cartridge (none
uses one yet); listening on a board (no board available); 16-bit arrays from
`prg32_audio_convert.py`; buses and voice allocation without silent loss;
time-stamped cartridge commands; MOD; the Qt and iOS engines (companion
repositories: they must read the two flags and the feature bit).

**Increment 6 (2026-12-04)**, evidence in
[`evidence/phase-d-inc6-2026-12-04/`](../../evidence/phase-d-inc6-2026-12-04/checks.txt):

- [Music and SFX buses](../software/audio_engine.md#buses-and-lost-voices):
  tracker voices play on the music bus, cartridge calls on the SFX bus, and a
  channel can be moved to the music bus. Each bus has a volume between the
  channel and master volumes; its gain `v + (v >> 7)` is exactly unity at
  255, so no existing golden vector changed.
- Lost voices counted: voices stolen when every voice is busy, sounding
  voices overridden by the other bus, and notes or samples dropped. The
  legacy allocation is kept (findings 1 and 2 of the reference). The counts
  start at 0 for each cartridge and appear in `/api/runtime`.
- ABI 1.10 (hash `0x0c8e97ea`, feature `PRG32_FEATURE_AUDIO_BUSES`,
  `1 << 11`): `prg32_audio_set_bus_volume`, `prg32_audio_set_channel_bus`,
  `prg32_audio_loss_count`, `prg32_audio_free_voices`. ABI 1.9 cartridges
  stay loadable.
- Golden: 77 vectors. Three were added (`audio_buses`), and `cart_storage.txt`
  changed only through the ABI hash in its cartridge headers. Eight bus
  volumes match a reference frame by frame. Five mutations stop the harness.

**Increments 1 to 6 on the boards (2026-12-04)**, evidence in
[`evidence/phase-d-boards-2026-12-04/`](../../evidence/phase-d-boards-2026-12-04/checks.txt),
firmware 4872343 on an ESP32-C6 `pcb1` and the ESP32-P4 in bring-up:

- Clock: the engine rendered 22050 frames per second of host time within
  0.06% on both boards. A 20.000 s track timed from a late start took 19.999
  to 20.006 s. Timed from cartridge init it reads up to 150 ms short: console
  lines are printed when audio is rendered, and loading a cartridge drains
  the lead the engine has over the speaker
  ([logical audio clock](../software/audio_engine.md#logical-audio-clock)).
- Output stage: 22050 Hz on the C6, 16 kHz resampled and filtered on the P4,
  with no underrun while tracks played. The C6 counts 24 underruns during
  boot, before any cartridge runs; this is an open item.
- 16-bit samples: a cartridge that requires `audio_pcm16` loads and plays on
  both boards.
- Buses: a probe through ABI 1.10 counts 1 stolen, 1 overridden, and
  1 dropped voice on both boards.
- Not run: listening. The test slots (C6 `cart7`, P4 `cart4`) and the saves
  partitions were written back from backups and compared equal.

**Not done in increment 6:** a guaranteed number of voices per bus (the plan's
"no silent loss" is met by counting, not by refusing or reserving);
time-stamped cartridge commands; MOD; listening on a board; a demo cartridge
that uses the buses; the Qt and iOS engines (they must add the buses, the
gain, the counters, and the four ABI entries).

**Increment 7 (2026-12-04)**, evidence in
[`evidence/phase-d-inc7-2026-12-04/`](../../evidence/phase-d-inc7-2026-12-04/checks.txt):

- [Scheduled commands](../software/audio_engine.md#scheduled-commands): a
  cartridge reads the engine clock (`prg32_audio_clock_ms`) and queues a
  note, a note-off, or a sample for an engine millisecond. The engine runs it
  at the first frame of that millisecond, as it does the tracker's events, so
  it no longer depends on when the cartridge's frame falls between buffers.
- A call for a millisecond already begun runs at the next one and is counted
  late; a call with all 32 queue slots in use is refused and counted. Both
  are new lost-voice kinds and appear in `/api/runtime`. `stop_all` and a
  cartridge load empty the queue.
- ABI 1.11 (hash `0xa54883e7`, feature `PRG32_FEATURE_AUDIO_SCHEDULE`,
  `1 << 12`): `prg32_audio_clock_ms`, `prg32_audio_note_at`,
  `prg32_audio_note_off_at`, `prg32_audio_play_sample_at`. ABI 1.10
  cartridges stay loadable.
- Golden: 80 vectors. A 24-call pattern renders the same PCM with buffers of
  441, 128, 97, and 1 frames; 25 calls start on their millisecond's first
  frame. Six mutations stop the harness.
- A probe through the ABI table gave the same results on QEMU, the C6 `pcb1`,
  and the P4: 32 calls queued, the 33rd refused, 1 late, 0 dropped. Its test
  slots and saves were restored from backups and compared equal.

**Not done in increment 7:** a guaranteed number of voices per bus;
scheduling of other calls (volume, pan, tempo); MOD; listening on a board; a
demo cartridge that uses the queue; the Qt and iOS engines (they must add the
clock, the queue, the two counters, and the four ABI entries).

**Increment 8 (2026-12-04)**, evidence in
[`evidence/phase-d-inc8-2026-12-04/`](../../evidence/phase-d-inc8-2026-12-04/checks.txt):

- [Voices and reserves](../software/audio_engine.md#voices-and-reserves): the
  ESP32-P4 build mixes 32 voices, the ESP32-C6 and QEMU 8, as the plan
  proposes; `CONFIG_PRG32_AUDIO_MAX_VOICES` now goes up to 32. Tracks keep to
  channels 0 to 7 on every target, so they sound the same and voices 8 to 31
  are the cartridge's.
- A cartridge can reserve voices for a bus. A bus playing fewer voices than
  its reserve always gets a voice from `play_sample`, and the other bus
  neither takes the free voices it is owed nor cuts its voices. Starts that
  would break a reserve are refused and counted. With no reserve, every
  start is the legacy one.
- ABI 1.12 (hash `0x544d8242`, feature `PRG32_FEATURE_AUDIO_VOICES`,
  `1 << 13`): `prg32_audio_voice_count`, `prg32_audio_reserve_voices`,
  `prg32_audio_bus_voices`. ABI 1.11 cartridges stay loadable.
- Golden: 86 vectors. The audio harness is also built for 32 voices; with 8
  it renders every output byte for byte the same. 20,000 random steps at 8
  and 32 voices never break a reserve and, with no reserve, always choose the
  legacy voice. Nine mutations stop the harness.

**Not done in increment 8:** reserves for named channels (a note on a channel
the other bus keeps is refused, not moved); the tracker's `SET_VOLUME` and
`SET_PAN` still set the mix of a cartridge voice on their channel (finding 9);
MOD; listening on a board; the Qt and iOS engines (they must add the voice
count, the reserves, and the three ABI entries).

**Increment 9 (2026-12-04)**, evidence in
[`evidence/phase-d-inc9-2026-12-04/`](../../evidence/phase-d-inc9-2026-12-04/checks.txt):

- [MOD playback](../software/audio_engine.md#mod-playback): a 4-channel
  ProTracker player written for PRG32 from the published format, under the
  project's MIT licence, with no third-party player code (chosen instead of
  vetting an outside library's licence). It reads the module in place from the
  cartridge, allocates nothing, checks every header field and the pattern
  data before playing, and plays on voices 0 to 3 and the music bus under the
  reserve rules. Ticks fall on millisecond boundaries of the engine clock, so
  the PCM is the same at every buffer size. Effects: all of 0 to F and the E
  commands except `E0x`, `E3x`-`E5x`, `E7x`, `E8x`, `EFx`.
- ABI 1.13 (hash `0x22f1daae`, feature `PRG32_FEATURE_AUDIO_MOD`, `1 << 14`):
  `prg32_audio_mod_play`, `prg32_audio_mod_stop`, `prg32_audio_mod_position`.
  ABI 1.12 cartridges stay loadable. `/api/runtime` reports `mod_position`.
- Golden: 90 vectors (4 added); no earlier audio vector changed,
  `cart_storage.txt` by the ABI hash only. Every effect traced
  tick by tick against hand-worked values; every truncation of the demo song
  and 3000 damaged modules refused or played safely under ASan and UBSan; 24
  mutations stop the harness. The demo module itself is a vector
  (`audio_mod_demo.mod`), so it can be compared by ear in another player.
- Finding 10: samples over 65535 frames never end (16.16 positions wrap); the
  MOD player refuses them, AUD0 blocks still load them.
- Boards: the probe passes on QEMU, the C6 `pcb1`, and the P4 (the song lasts
  10,599 engine ms as the harness predicts, plus one cartridge frame); no
  underrun while it loops on either board.

**Not done in increment 9:** the ignored effects above and modules of more
than 4 channels; samples over 65535 frames (finding 10); a demo cartridge in
`cartridges/`; listening on a board; the Qt and iOS engines (they must add the
player and the three ABI entries).

**Increment 10 (2026-12-04)**, evidence in
[`evidence/phase-d-inc10-2026-12-04/`](../../evidence/phase-d-inc10-2026-12-04/checks.txt):

- [Long samples](../software/audio_engine.md#long-samples): a voice's
  position is 32.16 fixed point in 64 bits, as are the loop end and length, so
  samples of 65536 samples and more end and loop where they should (finding
  10 resolved). The MOD player accepts every sample length of the format (up
  to 131070 bytes) and no longer returns `PRG32_AUDIO_MOD_ERR_SAMPLE`.
- Feature bit `PRG32_FEATURE_AUDIO_LONG_SAMPLES` (`1 << 15`) with no table
  entry: the ABI stays 1.13 (hash `0x22f1daae`). `cartridge build` requires it
  for an AUDIO block with a sample over 65535 samples, so older firmware
  refuses such a cartridge instead of looping it.
- Golden: 91 vectors (`audio_long.txt` added); no PCM vector changed;
  `audio_mod.txt` changed in two lines, the 65536-byte header case and the 60
  damaged modules once refused for their sample size, which now play. Ten
  single-voice cases and two MOD cases match a closed form at every frame and
  the PCM reference; six mutations stop the harness, among them the mixer of
  increment 9; ASan and UBSan clean at 8 and 32 voices.
- Boards: two probe cartridges (a 70000-frame AUD0 one-shot and a module with
  a 70000-byte sample) stop on the engine frame the rules give, within one
  cartridge frame, on QEMU, the C6 `pcb1`, and the P4. RAM: 8 bytes a voice
  (`g_prg32_audio` 5,736 bytes on the C6, 7,920 on the P4).

**Not done in increment 10:** a demo cartridge in `cartridges/`; the ignored
MOD effects and modules of more than 4 channels; listening on a board; the Qt
and iOS engines (they must use 64-bit positions and honour the feature bit).

**Increment 11 (2026-12-04)**, evidence in
[`evidence/phase-d-inc11-2026-12-04/`](../../evidence/phase-d-inc11-2026-12-04/checks.txt):

- [48 kHz on the ESP32-P4](../software/audio_engine.md#output-stage): the P4
  profile sets `CONFIG_PRG32_AUDIO_SAMPLE_RATE=48000` (16000 before; the
  Kconfig range now reaches 48000). The ES8311 takes MCLK 12.288 MHz from the
  audio PLL; the engine still mixes at 22050 Hz and the output stage
  interpolates up, with no filter above the engine rate. The I2S DMA queue
  holds at least 23.2 ms at any rate (9 buffers of 128 frames at 48 kHz); the
  C6 keeps its 4.
- [Audio task core](../software/audio_engine.md#audio-task-core): a Kconfig
  choice pins the audio task to any core, core 0, or core 1 on two-core chips;
  the P4 profile states core 1. Single-core targets are unchanged.
- `/api/runtime` reports `render_us`, `render_max_us`, and `task_core`
  (diagnostics, not the cartridge ABI, which stays 1.13).
- Golden: 92 vectors (`p4_48000` added, 48 kHz mono for 10 s); every sample at
  48 kHz mono and stereo equals the reference resampler; no other vector
  changed; ASan and UBSan clean.
- Boards: the P4 plays 47997 output frames per host second (bounds 47928 to
  48066 over 20 s) with 0 underruns, idle, with 32 filtered voices, and with
  those voices under HTTP screenshot load. Those 32 voices take 58.8 % of a
  core; the longest buffer is 4.2 ms on core 1 and 8.1 ms on core 0. The C6
  (8 voices, 22050 Hz) takes 35.0 %, longest buffer 6.4 ms, 0 underruns.

**Listening (2026-12-04/05)**, evidence in
[`evidence/listening-2026-12-05/`](../../evidence/listening-2026-12-05/checks.txt):
the `bachdemo` sounds clean on the P4 at 48 kHz. On the C6 `pcb1` it buzzes;
the firmware before Phase D and the baseline of 2026-11-15 buzz the same, and
the board counts no underrun. The exact samples the C6 outputs, saved to a
WAV file, play clean on a computer, and an output scaled to 28 % (tried, then
removed) still buzzed: the noise comes from that board's audio hardware, on
which only one of the two MAX98357A speakers plays. A second `pcb1` board
with the same firmware and cartridge also plays through one speaker only,
with a steady hiss or hum; the user reports an issue in the board's stereo
configuration. Open: that stereo amplifier circuit (channel selection,
supply, speakers).

**Not done in increment 11:** an
image-rejection filter above the engine rate (linear interpolation leaves the
first image of a 5 kHz tone about 21 dB down, computed); a measurement with
the old 4-buffer queue at 48 kHz (both worst buffers measured also fit in its
10.7 ms); the MAX98357A option at 48 kHz.

**Increment 12 (2026-12-05)**, evidence in
[`evidence/phase-d-inc12-2026-12-05/`](../../evidence/phase-d-inc12-2026-12-05/checks.txt):

- [MOD playback](../software/audio_engine.md#mod-playback) completed: `E0x`
  (the Amiga filter, as a one-pole 3275 Hz low-pass on the module's voices),
  `E3x` glissando, `E4x` and `E7x` waveforms (sine, ramp, square; +4 keeps the
  position), `E5x` finetune, `E8x` and `8xx` panning. `EFx` is read and
  ignored: it rewrites sample memory, and PRG32 never writes the cartridge's
  module. Modules of 1 to 32 channels (`nCHN`, `nnCH`, `nnCN`, `CD81`,
  `OKTA`, `OCTA`, `TDZn`), channel `c` on voice `c`, up to the voice count (8
  on the C6 and QEMU, 32 on the P4); more return the new
  `PRG32_AUDIO_MOD_ERR_CHANNELS` (-5). `FLT8` is not accepted.
- Feature bit `PRG32_FEATURE_AUDIO_MOD_EXTENDED` (`1 << 16`) with no table
  entry: the ABI stays 1.13 (hash `0x22f1daae`).
- [`cartridges/moddemo`](../../cartridges/moddemo/README.md): "Eight Lanes",
  an original 8-channel module written by a script (computed samples), with
  a screen naming the effects of each part; built with `--required-feature
  audio_mod_extended`.
- Golden: 97 vectors (5 added: `audio_mod_ext.txt`, the 8-channel song's
  PCM and module, `audio_mod32.txt` from the 32-voice build); the only earlier
  vector changed is `audio_mod.txt`, in two lines (`6CHN` and `8CHN` on a
  4-channel test module now `TRUNCATED` instead of `FORMAT`). Every new effect
  traced against hand-worked values, the filter frame by frame; ASan and
  UBSan clean; 22 mutations of the new rules stop the harness.

**Not done in increment 12:** `EFx`; `FLT8` modules; the Amiga's two-pole
filter response (the one-pole stand-in is softer); the Qt and iOS engines
(they must add the channels, the effects, and the feature bit).

**Increment 13 (2026-12-05)**, evidence in
[`evidence/phase-d-inc13-2026-12-05/`](../../evidence/phase-d-inc13-2026-12-05/checks.txt):

- [Channel mix per bus](../software/audio_engine.md#channel-mix-per-bus):
  `prg32_audio_set_mix_mode(PRG32_AUDIO_MIX_PER_BUS)` gives the SFX bus its
  own channel volume and pan tables, so a track's `SET_VOLUME` and `SET_PAN`
  no longer change a cartridge's effect on the same channel (finding 9), and
  `play_sample` no longer changes the track's volume (finding 4). The music
  bus keeps the shared tables, so the tracker and the MOD player are
  unchanged. The shared mode stays the default and is the legacy engine
  exactly; every cartridge load returns to it.
- Scheduled `prg32_audio_set_channel_volume_at`, `_channel_pan_at`,
  `_bus_volume_at` and `prg32_audio_set_tempo_at` on the engine clock, in the
  same 32-slot queue as the notes of increment 7. ABI 1.14 (hash
  `0xe9738f6c`, 1.13 cartridges still load), feature `audio_mix` (`1 << 17`);
  `/api/runtime` reports `mix_mode`.
- Golden: 100 vectors (3 added: `audio_mix.txt` and the scheduled pattern's
  PCM, the same at 1-, 97-, 128- and 441-frame buffers); no earlier audio
  vector changed, `cart_storage.txt` only by the ABI hash. In the shared mode
  the other source changes 42,586 and 42,548 samples of the two findings'
  renders; in the per-bus mode 0. ASan and
  UBSan clean; 23 mutations of the new rules caught. `g_prg32_audio` 6080
  bytes on the C6 and QEMU (5936 before), 9224 on the P4 (9032).
- A probe through the ABI table on QEMU, the C6 `pcb1`, and the P4: the mode
  and queue results as in the harness, a scheduled tempo bringing a track's
  end from +1000 to +622 ms (seen at +660, +661 and +668 ms, one cartridge
  frame later), the mode switching every 4 s with 0 new underruns.

**Not done in increment 13:** listening to the two modes by the user; the
Qt and iOS engines (they must add the five calls, the SFX mix and the
feature bit).

**Increment 14 (2026-12-05)**, evidence in
[`evidence/phase-d-inc14-2026-12-05/`](../../evidence/phase-d-inc14-2026-12-05/checks.txt):

- [Voice handles](../software/audio_engine.md#voice-handles):
  `prg32_audio_play_sample_handle` and `prg32_audio_note_handle` return a
  handle, the voice index tagged with a generation that every start of that
  voice advances (cartridge, tracker or MOD). `prg32_audio_voice_playing`,
  `_stop`, `_release`, `_set_volume`, `_set_pan` and `_set_pitch` act on that
  one sound, with its own volume and pan; once it has ended they return -1
  and count `stale_handles`, even if the voice now plays another sound. A
  timed `note_handle` that did not start leaves no timer, so finding 3 is
  avoidable. The legacy calls are unchanged.
- [Sample lifetime and unload](../software/audio_engine.md#sample-lifetime-and-unload):
  `prg32_audio_release_sample` stops the voices of a sample and forgets it.
  The firmware clears the cartridge's audio (voices, tracker, MOD, samples)
  before it overwrites the execution window with the next cartridge and at
  unload, where it only stopped the voices and left a track running over the
  freed memory; the MOD player stops at an order past the module's patterns
  instead of reading past them. ABI 1.15 (hash `0x202d7587`, 1.14 cartridges
  still load), feature `audio_handles` (`1 << 18`).
- Golden: 103 vectors (3 added: `audio_handles.txt` and a handle pattern's
  mono and stereo PCM); no earlier audio vector changed, `cart_storage.txt`
  by the ABI hash and the `clear_assets` calls at load and unload. ASan and
  UBSan clean; 18 mutations of the new rules caught. `g_prg32_audio` 6088
  bytes on the C6 and QEMU (6080 before), 9232 on the P4 (9224).
- A probe through the ABI table on QEMU, the C6 `pcb1`, and the P4: every
  result as in the harness, a 200 ms timed note seen ended at +200 (QEMU) and
  +203 to +244 ms (boards, one cartridge frame and buffer later),
  `stale_handles` rising by one per refused call, 0 new underruns. The
  probe's first listening loop left the melody masked by the effect (its own
  checks had set the melody channel to volume 120, finding 4); the second
  build restores it, and the user heard the melody and the fading effect
  on both boards.

**Not done in increment 14:** the Qt and iOS engines (they must add the nine
calls, the generations and the feature bit); an on-target
observation of the unload fix (the runtime does not report the tracker
state, so it is checked by the harness and the firmware source test only).

**Increment 15 (2026-12-05)**, evidence in
[`evidence/phase-d-inc15-2026-12-05/`](../../evidence/phase-d-inc15-2026-12-05/checks.txt):

- [Board PCM self-test](../software/audio_engine.md#board-pcm-self-test):
  the six legacy scenarios that need no input file moved unchanged into
  `components/prg32_audio/audio_selftest.c`, built by the golden harness and
  the firmware. The firmware parks the audio task, keeps the engine lock,
  renders the twelve outputs (mono and stereo) in the golden configuration
  (8 voices, master volume 96, 441-frame buffers), hashes them with SHA-256,
  and restores the engine state. Refused while a cartridge runs.
- Transports: `POST /api/audio/selftest` and the device protocol's
  `AUDIO_SELFTEST` message (`0x10`, paged to fit the 1,024-byte frame, HELLO
  capability `audio_selftest`); `python3 -m prg32 {esp32c6,esp32p4,qemu}
  audio-selftest` compares the hashes with `tests/golden/vectors.json`.
  No ABI change.
- Golden: still 103 vectors, 0 mismatches, `audio_engine.txt` byte for byte
  the same after the move; a host build with the boards' 128-frame mix
  buffer reproduces the twelve vectors.
- On the targets: 12 of 12 equal on QEMU (protocol, twice), the P4
  (protocol and HTTP) and the C6 `pcb1` (HTTP), in 0.56 s, 0.99 s and
  1.94 s; no new underrun afterwards; refused with a cartridge running.

**Not done in increment 15:** the C6 device protocol path on a board with
working native USB (the `pcb1` board was reached over HTTP); self-test
scenarios for increments 4 to 14, the output stage at 16 and 48 kHz, and
`AUD0` blocks; the `AUDIO_SELFTEST` message in PRG32-Qt and PRG32-iOS.

**Increment 16 (2026-12-05)**, evidence in
[`evidence/phase-d-inc16-2026-12-05/`](../../evidence/phase-d-inc16-2026-12-05/checks.txt):

- [Board PCM self-test](../software/audio_engine.md#board-pcm-self-test)
  widened to every audio PCM vector: 13 scenarios moved unchanged from the
  golden harness into `audio_selftest.c` (`pcm16`, `buses`, `schedule`,
  `reserve`, `mix_schedule`, `handles`, `mod`, `mod8`, `bachdemo`,
  `blackjack`, `bachdemo_c6_cadence`, `bachdemo_p4_cadence`,
  `bachdemo_p4_48000`, and `voices32` on 32-voice builds). The harness keeps
  its checks around each (the other buffer sizes through
  `prg32_audio_selftest_render_one()`, energies, end positions); the firmware
  embeds the two AUD0 blocks and two MOD songs it plays (copies of golden
  outputs, `golden.py --write-selftest-data`). No ABI change.
- Golden: still 103 vectors, 0 mismatches, also under ASan and UBSan; a host
  build with the boards' 128-frame mix buffer and the firmware's data
  reproduces 35 outputs (8 voices) and 37 (32 voices).
- On the targets: 35 of 35 equal on QEMU (twice) and the C6 `pcb1` (HTTP),
  37 of 37 on the P4 (protocol and HTTP), in 8.3 s, 39.7 s and 18.7 s; no new
  underrun afterwards. Images 28 KiB larger.

**Not done in increment 16:** the C6 device protocol path (the `pcb1`
board's native USB is dead); the self-test in PRG32-Qt and PRG32-iOS; board
stress tests and external I2S stereo, the rest of the Phase D exit.

**Increment 17 (2026-12-05)**, evidence in
[`evidence/phase-d-inc17-2026-12-05/`](../../evidence/phase-d-inc17-2026-12-05/checks.txt):

- [Board stress test](../software/audio_engine.md#board-stress-test): a
  firmware task (`components/prg32_audio/audio_stress.c`) calls the public
  engine API every 20 ms for 1 to 600 s: every voice busy (the 8-channel MOD
  song, filtered synth notes, looped 16-bit samples through handles), the
  scheduled-call queue filled until it refuses, channel, bus, mix-mode and
  reserve changes. The engine state is saved under the lock and restored;
  a cartridge load ends a run first. The firmware reports underruns, the
  longest buffer, the audio task's CPU time, stacks and heap; the host
  checks them against stated limits. No ABI change.
- Transports: `POST` and `GET /api/audio/stress` and the device protocol's
  `AUDIO_STRESS` message (`0x11`, HELLO capability `audio_stress`);
  `python3 -m prg32 {esp32c6,esp32p4,qemu} audio-stress`, with `--load-url`
  for screenshot load on the board's HTTP server.
- On the targets, every limit met: the C6 `pcb1` (HTTP) 60 s without load
  and 120 s with 105 screenshots, 0 underruns, longest buffer 5.3 and 7.8 ms
  of a 23.2 ms queue, 33.7 and 43.3 % CPU; the P4 (protocol 60 s, HTTP 120 s
  with 132 screenshots) 0 underruns, 7.7 and 8.5 ms of 24 ms, 57 to 58 % CPU;
  QEMU (protocol, 20 s) every check that applies. The self-test still matched
  every golden vector afterwards. A first run with the driver below the HTTP
  server's priority made 18 % of its ticks under load; it now shares that
  priority.

**Not done in increment 17:** the plan's stress validation, at least 30
minutes per physical profile with graphics, audio, network and input at once
(runs so far: up to 120 s, audio with HTTP load only); runs with a
cartridge's own frames competing (the driver stands in for one, and a run
refuses to start while a cartridge is loaded); the C6 device protocol path
(the `pcb1` board's native USB is dead); `AUDIO_STRESS` in PRG32-Qt and
PRG32-iOS; external I2S stereo, the rest of the Phase D exit.

**Increment 18 (2026-12-05)**, evidence in
[`evidence/phase-d-inc18-2026-12-05/`](../../evidence/phase-d-inc18-2026-12-05/checks.txt):

- [Board soak test](../software/audio_engine.md#board-soak-test), the plan's
  stress validation: `python3 -m prg32 {esp32c6,esp32p4} soak` runs a stored
  cartridge (MODDemo: the 8-channel MOD song and a screen redrawn every frame)
  for 30 minutes, presses a key every 3 s, fetches screenshots back to back,
  polls `/api/runtime` every 10 s, and checks underruns, the engine rate, the
  frame rate, the heap, restarts, keys and requests. No ABI change.
- Firmware: [`POST /api/key`](../software/api.md#controller-keys), the
  device protocol's KEY request over HTTP for a host that reaches the board
  only over the network, with the KEY parser moved to
  `prg32_key_request.c` and shared (the protocol's answers unchanged on
  QEMU); `/api/runtime` adds `uptime_ms`, `heap_free` and `heap_min`.
- Results: the P4 met every limit (0 underruns, 17.5 frames/s under load,
  1,355 screenshots, 455 keys). The C6 `pcb1` met every limit but one: one
  underrun in 30 minutes under load, a buffer held up 27.9 ms against a
  23.2 ms DMA queue, while the audio task averaged 24 % of the core; 30
  minutes without load added none. The screenshot load takes MODDemo on the
  C6 from 16.5 to 5.5 frames/s (P4: 20.0 to 17.5).
- Found: every refusal of the firmware's older HTTP handlers is status 500,
  not the 400 they pass (a bare number is not an ESP-IDF
  `httpd_err_code_t`); `POST /api/key` answers 400. Recorded in the
  [API conventions](../software/api.md#common-conventions).

**Not done in increment 18:** the C6's underrun under network load (a
deeper DMA queue or other task priorities, a design choice); a resettable
longest buffer in `/api/runtime`, so that a soak sees each run's own; a
cartridge with heavier graphics than MODDemo; the other HTTP handlers' status
codes; the C6 device protocol path (the `pcb1` board's native USB is dead);
`AUDIO_STRESS` in PRG32-Qt and PRG32-iOS; external I2S stereo.

**HTTP status codes (2026-12-05)**, evidence in
[`evidence/http-status-codes-2026-12-05/`](../../evidence/http-status-codes-2026-12-05/checks.txt):
the 29 bare numbers passed to `httpd_resp_send_err()` in
`prg32_http_games.c` and `prg32_http_scores.c` are now ESP-IDF's
`HTTPD_*` names, so refusals answer 400 or 403 instead of 500
([API conventions](../software/api.md#common-conventions));
`tests/test_http_status_codes.py` refuses a bare number in any firmware
source. No SDK, Construction-Kit or CartridgeStore host depended on 500
([web deployment status](../software/web_usb_deployment.md#status-reviewed-2026-10-29)).

**Increment 19 (2026-12-07)**, evidence in
[`evidence/phase-d-inc19-2026-12-07/`](../../evidence/phase-d-inc19-2026-12-07/checks.txt):

- [`EFx`](../software/audio_engine.md#mod-playback), ProTracker's invert
  loop, the one MOD effect left: a channel's counter grows by ProTracker's
  table each tick and inverts the next byte of its sample's loop at 128. The
  module is never written: the inverted bytes are bits in a 512-byte RAM
  bitmap (4096 sample bytes per module, a sample that no longer fits plays
  its own bytes), which the mixer applies to every MOD byte it reads. A new
  module start clears them. Feature bit `audio_mod_invert_loop` (`1 << 22`),
  ABI 1.16 and its hash unchanged.
- Golden vectors: `audio_mod_funk.txt` traces the inverted bytes tick by tick
  against hand-worked sets; an original 4-channel song with `EFx`
  (`audio_modfunk_*`) is a new self-test scenario, `modfunk` (37 outputs, 39
  on the P4). No earlier PCM vector changed; `audio_mod_ext.txt` changed only
  in its `EFx` trace's name. 16 mutations of the rules caught, all outputs
  equal under ASan and UBSan.
- On the targets: the audio self-test 37 of 37 on QEMU and the C6 `pcb1`, 39
  of 39 on the P4, `modfunk` included; 60 s stress tests with screenshot load
  met every limit on the C6 (0 underruns, longest buffer 7.6 ms of 46.4 ms)
  and the P4 (0 underruns, 8.3 ms of 64 ms); the QEMU smoke test passed.

**Not done in increment 19:** listening to the EFx song on a board (the
self-test proves the PCM, not the speakers); `EFx` in PRG32-Qt and
PRG32-iOS, whose engines are not this player yet; `FLT8` modules.

## Phase E Progress

Specification: [Phase E](unified_platform_plan.md#phase-e-input). Requirements
IN-01 and IN-02 stay NOT RUN until the remaining USB parts (keys, hubs,
three devices at once) are done; the five-target input trace (the exit
criterion) passed in increment 14. Bluetooth and BLE input are no longer part
of the plan ([removed 2026-12-07](#bluetooth-removed)).

1. **USB HID game controllers on the P4** (2026-12-04,
   [evidence](../../evidence/p4-usb-hid-2026-12-04/checks.txt)): the USB-OTG
   port runs as a host (`CONFIG_PRG32_USB_HID`, ESP32-P4 only); a report
   descriptor parser maps gamepads and joysticks to the existing input
   register and axes; disconnect releases every button. The A500 Mini Joypad
   was checked button by button on the board in USB-A port 1
   ([USB game controllers](../hardware/usb_gamepad.md)).
2. **USB keyboards and mice on the P4** (2026-12-05,
   [evidence](../../evidence/p4-usb-kbm-2026-12-05/checks.txt)): the
   descriptor walker moved to `prg32_hid_descriptor.c`, shared by the
   controller, keyboard, and mouse decoders (the controller tests unchanged).
   Keyboards press the QEMU keyboard mapper's keys, from a key array (with
   rollover reports skipped) or a key bitmap; mice turn their movement over
   25 ms windows into the stick axes, which return to 0 within 50 ms of the
   mouse stopping, and their buttons into A, B, SELECT, L, R. One interface can
   hold a keyboard and a mouse (wireless receivers); a boot keyboard or mouse
   whose descriptor cannot be read is switched to the boot protocol. No ABI
   change, no text or pointer ABI. Host-tested under AddressSanitizer; the
   QEMU, C6 `pcb1`, and P4 firmware build. On the board, a wired mouse (A, B,
   four directions, axes) and the keyboard of a wireless receiver
   (`24ae:1006`: arrows, `A`, `H`, `Z`, `J`, `X`, `Enter`, `Space`, two keys
   at once) worked in USB-A port 1; one of the receiver's keyboard interfaces
   came up through the boot-protocol fallback. **Not done**: the other keys
   and mouse buttons on the board, why that interface's descriptor was not
   read, a game, tuning the mouse window, latency, hubs (ESP-IDF 5.4 has no
   transaction translator on the P4), the five-target input trace.
3. **Typed keys and the mouse for cartridges, ABI 1.16** (2026-12-05,
   [evidence](../../evidence/read-key-2026-12-05/checks.txt)): ABI 1.16
   appends `prg32_read_key()` (feature `read_key`, index 179), the next
   character typed (ASCII, US layout with Shift and Caps Lock, Enter,
   Backspace, Tab, Escape, Delete) or 0, and `prg32_read_mouse()` (feature
   `read_mouse`, index 180), the mouse movement since the last call (X, Y,
   wheel) and its buttons, 1 while a mouse is connected. Sources: the QEMU
   keyboard and USB keyboards on the P4; USB mice on the P4. The C6 returns 0
   for both and QEMU 0 for the mouse. ABI 1.15 cartridges stay loadable.
   Host-tested under AddressSanitizer and in the golden QEMU key trace; a
   probe cartridge read 22 characters as expected on QEMU and the mouse's "no
   mouse" result. On the P4 a hand-run probe read the wireless receiver's
   typing (letters, Shift symbols, Enter, Backspace, Tab) and its mouse
   (movement, left and right, wheel); a logging build showed its wheel sends
   5 to 11 counts per turn and its wheel click is button 2, as decoded.
   **Not done**: Escape, Delete, Caps Lock and the wired mouse on the board
   with these calls, PRG32-QT and PRG32-iOS (they must provide both calls before
   they load ABI 1.16 cartridges), typing through the device protocol (KEY
   presses buttons only), a PRG32 Python binding, key repeat, other keyboard
   layouts.
4. **USB input latency on the P4** (2026-12-06,
   [evidence](../../evidence/p4-input-latency-2026-12-06/checks.txt)): the USB
   host times every report in three histograms (decode to the published
   state, the wait for the first read, the report interval), served by
   `GET /api/input/latency` and read by `prg32 esp32p4 input-latency`. With
   the wireless receiver's three HID interfaces in use: decode p95 14 to
   54 us (target 5 ms), read p50 37 ms in a 25 frames/s game (one frame) and
   59 ms in the setup menu (its 80 ms loop wait), report interval 8.1 ms. The
   `/api` index reply, invalid JSON before, is fixed. **Not done**: three
   physical devices at once (BLOCKED: one port, no hub support for low- and
   full-speed devices on ESP-IDF 5.4), the USB polling and driver hand-over
   before PRG32 sees a report (needs an external reference).
5. **Typed text over the device protocol** (2026-12-06,
   [evidence](../../evidence/type-text-2026-12-06/checks.txt)): the TYPE
   message (`0x12`, HELLO capability `type`) queues up to 32 characters for
   `prg32_read_key()`, whole or refused, on every target, so the ESP32-C6
   gets typed keys for the first time and typed-key traces can be scripted
   (`prg32 {esp32c6,esp32p4,qemu} type`). It presses no button. No ABI change.
   On QEMU and the ESP32-P4 the read-key probe read 62 characters typed in
   three requests, control keys included, and seven malformed requests were
   refused with no key typed; with no reader the queue took 32 characters and
   refused the 33rd. **Not done**: on an ESP32-C6 board (the attached
   `pcb1` board's native USB does not answer; the firmware builds), an HTTP
   route, the browser client and PRG32-Qt
   ([follow-ups](../software/web_usb_deployment.md#status-reviewed-2026-10-29)),
   the five-target input trace itself.
6. **Input arbitration** (2026-12-06,
   [evidence](../../evidence/input-arbitration-2026-12-06/checks.txt)): the
   sources are joined, then LEFT with RIGHT and UP with DOWN read as neither,
   whichever sources pressed them (the restart hotkey is checked first); one
   analog device drives both axes, the one that left rest first until it is
   back at rest, between the GPIO stick and USB and among the USB devices
   (before, each axis took the first source moving it). Dead zones,
   hysteresis, and disconnect release were already in place. The golden
   controller traces of every profile changed on purpose in their LEFT+RIGHT
   and UP+DOWN lines and gained cross-source cases; every axis value stayed
   the same. On QEMU a probe cartridge read the expected 12 changes with
   RIGHT from KEY against LEFT from the keyboard. No ABI change. **Not done**:
   two analog USB devices on the P4 board (only one is at hand), the same
   rules in PRG32-Qt and PRG32-iOS
   ([input rules](../software/platform_port.md#input-rules)), and the stick
   direction bits still join the register while another stick drives the
   axes (documented).
7. **Input trace** (2026-12-06,
   [evidence](../../evidence/input-trace-2026-12-06/checks.txt)): the
   tool for the Phase E exit criterion. `prg32 {esp32c6,esp32p4,qemu}
   input-trace` builds and runs a trace cartridge, plays a script of KEY
   presses and TYPE text, and reads back each input change and typed key the
   cartridge read, plus the game state a tiny game computed from those events
   alone. It compares them with the expected trace, with no frame numbers or
   times. The trace cartridge's own C code is host-tested against the
   expected trace. On QEMU the default script (45 events) gave the expected
   trace three times in a row, and a wrong expected file was caught. On the
   ESP32-P4, two runs of four equalled the QEMU trace. The other two each had
   one split frame: the buttons from before a KEY press and the Y axis from
   after it, because the axis calls read the register again while the
   protocol task runs on the other core. The game state matched in every run.
   No firmware change, no ABI change. Increment 8 fixed the split frames.
   **Not done**: the C6 board (its native USB does not answer), and PRG32-Qt
   and PRG32-iOS, which must run the same cartridge and script for the
   five-target exit.
8. **One input snapshot per frame** (2026-12-06,
   [evidence](../../evidence/input-frame-2026-12-06/checks.txt)): the main
   loop reads the controller and the analog axes once, before the
   cartridge's calls. `prg32_input_read()`, `_read_player()`, `_read_menu()`,
   `prg32_input_axis_x()` and `_y()` return that snapshot on the main task for
   the rest of the frame. The firmware's own waiting loops (setup menus, text
   entry, `prg32_input_wait_released()`) read live through
   `prg32_input_menu_live()`, which also refreshes the snapshot. A 0 ms
   remote key press is now seen in two frames. No ABI change.

   Checks:
   - the golden controller traces gained a `[frame]` section, with no
     existing line changed;
   - QEMU's smoke test passed and its input trace gave the expected trace
     three times;
   - on the ESP32-P4, six runs of six gave the expected trace, where two of
     four had failed before the fix;
   - the C6 `pcb1` firmware builds.

   **Not done**: the C6 board, and PRG32-Qt and PRG32-iOS (they should read
   input once per frame too).
9. **Typed text over HTTP** (2026-12-06,
   [evidence](../../evidence/type-http-2026-12-06/checks.txt)): `POST
   /api/type` takes the TYPE message's JSON and applies the same rules with
   the same parser: 1 to 32 characters, typed whole or refused, with the same
   error texts as HTTP 400. It is listed in `GET /api`. `type --url` uses it on
   every target, resending while the queue is full (`type_text_with()`).

   Checked on the ESP32-P4 board:
   - the `/api` listing;
   - 32 characters accepted with no reader and the 33rd refused;
   - seven malformed requests refused with their texts;
   - 68 characters typed in three requests, read in order by the input
     trace cartridge;
   - `type --url`, with the default input trace still matching.

   The same checks passed over HTTP alone on the ESP32-C6 board, which uploaded
   and ran the trace cartridge over HTTP. It took 51 characters, more than the
   queue holds, and its screenshot showed the score, event count and text
   those keys give. This was the C6's first typed-key test on a board.

   No ABI change. **Not done**: QEMU starts no HTTP server outside multiplayer
   and setup, so it has no HTTP test; the input trace on the C6 (it needs the
   device protocol, which that board's native USB does not answer); a text box
   in the browser client or the Store (other repositories).
10. **The input trace over HTTP** (2026-12-06,
   [evidence](../../evidence/input-trace-http-2026-12-06/checks.txt)): `GET
   /api/saves/export` and `POST /api/saves/delete` read and delete one save
   with the save messages' code ([Saves](../software/api.md#saves)).
   `input-trace --url` then uploads, runs, presses keys, types and reads the
   save over HTTP ([over HTTP](../software/input_trace.md#over-http)).

   Checked on the boards:
   - the ESP32-C6 `pcb1`, over HTTP alone: the expected trace in three runs
     of three. It is the first input trace on a C6 board;
   - the ESP32-P4: three runs of three over HTTP and two of two over the
     device protocol. The HTTP export of a kept save equals `save-export`'s,
     byte for byte;
   - both boards: 14 probe checks of the routes' refusals;
   - QEMU: the expected trace over the device protocol.

   All eight board traces are the same. So the firmware targets agree: QEMU,
   the C6 and the P4. No ABI change. **Not done**: PRG32-Qt and PRG32-iOS,
   so the five-target exit stays open (other repositories); an HTTP save
   import.
11. **USB hotplug on the P4** (2026-12-06,
   [evidence](../../evidence/usb-hotplug-2026-12-06/checks.txt)): the USB
   host counts connections, disconnections, left-out interfaces and failed
   opens, and lists the open interfaces in `GET /api/input/latency`. An
   interface unplugged while it is being opened is now closed once and its
   slot left free; before, the slot could stay started with no device.
   `prg32 esp32p4 input-hotplug` runs the input trace cartridge and guides a
   person through hold, unplug, replug and press
   ([hotplug](../hardware/usb_keyboard_mouse.md#hotplug)).

   On the P4 board, the A500 Mini Joypad passed three cycles of three: each
   unplug released the held direction and recorded nothing else, the
   controller opened again, and a press was read after it. The wireless
   receiver came back with its three interfaces after each of four unplugs,
   but its mouse moved too much for the command to see a steady key press.
   Over that boot: 16 disconnections, 17 connections, no failure. No ABI
   change. **Not done**: the release check with a keyboard or mouse, an
   unplug during the open on the board (source-tested only), hubs.
12. **Wi-Fi and USB together on the P4** (2026-12-06,
   [evidence](../../evidence/p4-connectivity-2026-12-06/checks.txt)): `prg32
   esp32p4 connectivity` loads Wi-Fi with back-to-back screenshots and the
   USB-UART bridge with back-to-back HELLO requests while the input trace
   cartridge runs, first with the USB device untouched, then while a person
   uses it ([Wi-Fi and USB together](../hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together)).
   With the A500 Mini Joypad: 35 screenshots and 1218 HELLO requests with no
   error, 131.6 KB/s idle and 126.6 KB/s busy over Wi-Fi, USB decode p95
   14 us, no disconnection, and 47 input changes read by the cartridge, whose
   save was read over Wi-Fi and listed over the UART. No firmware or ABI
   change. **Not done**: one run only, a keyboard or mouse in place of the controller.
13. **Keyboard hotplug and keys on the P4** (2026-12-06,
   [evidence](../../evidence/usb-keys-2026-12-06/checks.txt)): with the
   wireless receiver's mouse switched off, its keyboard passed
   `input-hotplug` in three cycles of three. `prg32 esp32p4 input-keys` asks
   for keys one step at a time and compares what `prg32_read_key()` gave
   the input trace cartridge ([checking the keys](../hardware/usb_keyboard_mouse.md#checking-the-keys)).
   Escape (27), Delete (127), Caps Lock on and off, Shift with Caps Lock,
   shifted symbols, Tab, Backspace and Enter were read right. The command
   reported six of nine steps failed: keys arrived a step late, and the
   keyboard is not a US layout, so its symbol keys type other US characters
   (documented: PRG32 types the US layout). No firmware or ABI change.
   **Not done**: the keypad (none on this keyboard), the symbols on a US
   keyboard, the wired mouse with `prg32_read_mouse`, other layouts.
14. **The exit criterion on five targets** (2026-12-06,
   [evidence](../../evidence/input-trace-five-targets-2026-12-06/checks.txt)):
   the default script gave the expected trace, 45 events and
   `hash=0xa4a422dd`, on QEMU (3 of 3, firmware from `6e873e5`), the P4
   (3 of 3 over its USB-UART bridge), the C6 (increment 10's 3 of 3 over
   HTTP; its firmware has not changed since), PRG32-Qt (6 of 6 on macOS,
   3 of 3 on an iPhone) and PRG32-iOS (headless, Simulator and iPhone)
   ([five targets](../software/input_trace.md#five-targets)). Qt and iOS
   reached ABI 1.16 in their own repositories, in pull requests
   riscv-prg32/PRG32-QT#6 and riscv-prg32/PRG32-iOS#3, open when this was
   recorded. No firmware or ABI change. **Not done**: the C6 board again
   (not connected), Qt and iOS on their other platforms, the trace through
   each target's own buttons.
15. **The wired mouse through `prg32_read_mouse()`** (2026-12-06,
   [evidence](../../evidence/usb-mouse-2026-12-06/checks.txt)):
   `prg32 esp32p4 input-mouse` runs a new mouse check cartridge
   (`tests/input_mouse/mouse.c`) and asks for moves, clicks and wheel turns
   one at a time ([checking the mouse](../hardware/usb_keyboard_mouse.md#checking-the-mouse)).
   A wired two-button mouse without a wheel passed all six steps it has:
   - the four moves read 803 to 1594 counts the right way, with the stick
     axis and the direction following;
   - the axes were at 0 49 to 50 ms after the last movement, which is the
     documented two 25 ms windows;
   - left read as A and right as B.

   Its middle, side and wheel steps were skipped. Two earlier runs failed
   and are kept in the evidence:
   - a first run where moves went diagonally and the command read the
     cartridge's event ring only at the end of a step (fixed: it reads every
     poll);
   - a run where the prompts were missed.

   No firmware or ABI change. **Not done**:
   - middle and side buttons on a mouse that sends them;
   - the wheel steps (the receiver's wheel was read in increment 3, not
     with this command);
   - tuning the window and the full-deflection count.
16. **USB HID transfer errors** (2026-12-07,
   [evidence](../../evidence/platform-alignment-2026-12-07/checks.txt)): the
   USB HID host (`prg32_usb_hid.c`) no longer leaves an interface's buttons
   held after a failed IN transfer, which `usb_host_hid` 1.2.1 does not
   submit again. It releases the interface's input, restarts it at most three
   times in a row, and counts `transfer_errors`, `restarts` and `lost_events`
   in `GET /api/input/latency` ([transfer errors](../hardware/usb_keyboard_mouse.md#transfer-errors)).
   Source-tested; on the P4 the wireless receiver's three interfaces opened
   with every counter at 0. **Not done**: a device that produces transfer
   errors, so the restart has not run on the board.

### Bluetooth Removed

On 2026-12-07 Bluetooth and Bluetooth LE input were taken out of the plan and
the firmware, to keep RAM for games (at least 110 KiB of free heap while a
game plays on the ESP32-C6, 140 KiB on the ESP32-P4; see
[memory](../hardware/memory.md)). The history stays in the evidence:

- BLE HID on the ESP32-C6 (2026-12-06,
  [evidence](../../evidence/ble-c6-feasibility-2026-12-06/checks.txt)) was
  measured and stopped: 27,294 bytes more static RAM and 4% of the app
  partition left. Its code never entered the tree.
- The first increment 16, a Bluetooth LE HID host on the ESP32-P4 through the
  DEV-KIT's ESP32-C6 (2026-12-07,
  [evidence](../../evidence/ble-p4-2026-12-07/checks.txt)), started and
  scanned but never paired a device; it cost about 122 KB of image and left
  83,804 B of heap at the setup menu. Its commit (`6d75ac4`) was reverted:
  `prg32_ble_hid.c`, `prg32_hid_device.c`, `/api/ble`, `prg32 esp32p4 ble`,
  and the NimBLE and ESP-Hosted Bluetooth options are gone, and the USB host
  decodes reports as it did before it. Increment 16 is now the USB HID
  transfer-error revision above.

## Phase F Progress

**Increment 1 (2026-12-03)**, evidence in
[`evidence/phase-f-inc1-2026-12-03/`](../../evidence/phase-f-inc1-2026-12-03/checks.txt):

- [Save ABI](../software/save_abi.md): ABI 1.9 appends seven `prg32_save_*`
  calls and the feature bit `saves`; ABI 1.8 cartridges stay loadable. Saves
  are keyed by the application identity (metadata `id`, or `name:` and the
  header name), nine slots of up to 16 KiB, 64 KiB per application, 64 saves
  per console.
- `prg32_save.c` keeps `.prg32sav` containers in a new 512 KiB `saves`
  partition at `0x330000` (two banks); a container's magic and a bank's header
  are written last, so a power loss leaves every save old or new. The golden
  save trace cuts power before every flash operation of a format, an
  overwrite, a delete, and a compaction (33 vectors in all).
- `prg32/save/prg32sav.py` reads and writes the same bytes as the firmware
  (checked against the recorded container) and names applications as the
  console does.
- [`examples/features/save_data`](../../examples/features/save_data/README.md)
  ran on the QEMU ESP32-C3 and ESP32-C6 machines: its saves survived a QEMU
  restart. The `breadboard1` build keeps `0x408023a0`; `.bss` +1,896 bytes.

**Found while doing it:**

1. Compaction erases a 256 KiB bank, which stalls code running from flash for
   seconds on real hardware; audio may stutter (not measured; Phase D's "never
   block the audio task" applies). Erasing in smaller steps between frames is
   a possible later improvement.
2. The firmware has no wall clock, so `timestamp` is always 0.

**Increment 2 (2026-12-03)**, evidence in
[`evidence/phase-f-inc2-2026-12-03/`](../../evidence/phase-f-inc2-2026-12-03/checks.txt):

- [Export and import](../software/save_abi.md#export-and-import): the device
  protocol gains SAVE_LIST, SAVE_EXPORT, SAVE_IMPORT, SAVE_DELETE, and
  SAVE_DATA behind a `saves` HELLO capability
  ([save messages](../software/usb_protocol.md#save-messages)); older hosts and
  firmware are unaffected. The CLI has `save-list`, `save-export`,
  `save-import`, and `save-delete` under `esp32c6` and `qemu`.
- The firmware side is `prg32_save_host_*()` in `prg32_save.c`: it names the
  application, so saves move with or without a cartridge loaded. An import is
  validated whole, in RAM, before any flash operation, then takes the same
  quota, room, and magic-last commit as a cartridge's write.
- The golden transfer trace (`save_transfer.txt`, `save_export.bin`; 35
  vectors in all) covers 20 malformed containers, quota and room, a copy of
  every save to a second console, and a power cut before every flash
  operation of an import; the 33 earlier vectors did not change. Compaction
  now keeps only a 256-byte table on the stack, for the protocol task.
- On both QEMU machines the end-to-end check passed 22/22, and a save
  exported on the ESP32-C3 machine imported on the ESP32-C6 machine. The
  `pcb1` firmware builds with `prg32_cart_exec` at `0x408023a0`: RAM +112
  bytes, flash +6,516 bytes.

**Increment 3 (2026-12-06)**, evidence in
[`evidence/phase-f-inc3-2026-12-06/`](../../evidence/phase-f-inc3-2026-12-06/checks.txt):

- [Store counters](../software/save_abi.md#store-counters): the store counts
  mounts, commits, compactions, erase times and flash failures since boot,
  reported in SAVE_LIST (`store`, additive) and the new `GET /api/saves`; a
  third golden trace, `save_counters.txt` (the other save vectors unchanged).
- `POST /api/saves/import`, and `--url` for the `save-*` commands, so a board
  reached only over the network (the C6 `pcb1` board, whose native USB does
  not enumerate) exchanges saves too. A save went from the P4 (protocol) to
  the C6 (HTTP) and from the C6 to the P4, identical except its sequence.
- [On real flash](../software/save_abi.md#on-real-flash), with the new
  `save-faults`: on the C6 a 16 KiB commit takes about 40 ms and a compaction
  0.70 to 0.75 s (0.37 s of erase); on the P4 70 ms and 0.9 s. Chip resets
  through the USB-UART bridge's RTS during compacting writes (18 on each
  board) left every save old or new, other applications' saves unchanged,
  and the store taking the next write; one P4 reset fell between the new
  bank's header and the commit and recovered as designed.

**Found while doing it:**

1. The first C6 run's resets all fell before the compaction finished: the
   delay starts when the body has left the host, and the HTTP transfer was
   still under way. The resets now span 1.5 times the write (the store's own
   time over the protocol) and a run fails unless they land on both sides of
   the commit.
2. Only one reset (P4) fell between the new bank's header and the
   container's magic, a window of tens of milliseconds; none on the C6. A
   reset keeps the flash powered, so a real power cut is still covered only
   by the golden trace.
3. A bank that was never written erases in 18 ms (C6) or 124 ms (P4), against
   0.37 s and 0.48 s once written: the first compaction on a new board is
   faster than later ones.

**Increment 4 (2026-12-06)**, evidence in
[`evidence/phase-f-inc4-2026-12-06/`](../../evidence/phase-f-inc4-2026-12-06/checks.txt):

- [Output gaps](../software/audio_engine.md#output-gaps): the audio task
  measures the time between two buffers it hands to I2S; `/api/runtime`
  reports the longest gap, the writes later than the DMA queue lasts, and how
  long old sound played. `save-audio` reads them around save commits and
  compactions.
- [Audio during a compaction](../software/save_abi.md#audio-during-a-compaction)
  (finding 1 of increment 1): with whole-bank erases (64 KiB blocks) each
  compaction ran the output dry four times, 779 ms in three compactions on
  the C6 and 1,074 ms on the P4, and the underrun counter counted none.
  The store now erases one 4 KiB sector per call: 0.4 to 2.9 ms on the C6,
  gaps within a buffer of the queue. On the P4 one sector takes about 40 ms,
  longer than its 24 ms queue, and sectors made it worse (2,773 ms); the new
  Kconfig option `PRG32_SAVE_ERASE_WHOLE_BANK` kept whole-bank erases in the
  P4 profile. Plain commits never ran the output dry. (Increment 5 found the
  C6 result wrong and removed the option.)

**Found while doing it:**

1. The underrun counter misses stalls caused by the flash: its interrupt
   is not in internal RAM, so it waits out the erase and then sees one event
   at most. It counted 0 where the output played old sound 12 times.
2. Sector erases are not always shorter in sum: on the P4's flash 64 sectors
   take 2.6 s against 0.48 s for four blocks.
3. A compaction on the C6 now takes 1.55 s against 0.7 s, because erasing a
   bank sector by sector takes 1.2 s against 0.37 s.

**Increment 5 (2026-12-06)**, evidence in
[`evidence/phase-f-inc5-2026-12-06/`](../../evidence/phase-f-inc5-2026-12-06/checks.txt):

- A deeper P4 audio queue: Kconfig `PRG32_AUDIO_QUEUE_MIN_MS`, 64 ms in the
  P4 profile (24 buffers at 48 kHz; 24 ms before), and every target erases
  sectors again (the whole-bank option is gone).
- A 64 ms queue alone did not help: 22 s of old sound in ten P4
  compactions. The [output gap](../software/audio_engine.md#output-gaps)
  counter now follows the sound queued, not the time between writes, and
  showed why: the I2S interrupt waited out each erase, and ESP-IDF's driver
  then handed back only the last buffer played, so the others were not
  refilled in time. `CONFIG_I2S_ISR_IRAM_SAFE` and `CONFIG_GDMA_ISR_IRAM_SAFE`
  in the common profile keep it running; the store also waits one tick
  after each sector, for the P4's audio task on the other core.
- [Results](../software/save_abi.md#audio-during-a-compaction): the P4
  counted no underrun in ten compactions (41 ms by the sound-end counter, at
  its precision); the C6, with its 23.2 ms queue, 21 underruns and about
  131 ms in five. A compaction takes 2.2 s on the C6 and 3.7 s on the P4.
  The P4's audio self-test (37 of 37) and 60 s stress test (0 underruns,
  longest buffer 7.8 ms of 64 ms) pass; the C6's self-test 35 of 35.

**Found while doing it:**

1. Increment 4's gap counter called the C6's sector erases clean (0.4 to
   2.9 ms); with the corrected counter the same firmware played about
   630 ms of old sound per compaction.
2. `CONFIG_I2S_ISR_IRAM_SAFE` alone changes nothing: ESP-IDF allocates the
   GDMA interrupt in IRAM only with `CONFIG_GDMA_ISR_IRAM_SAFE`.
3. Once the interrupt runs during erases, the underrun counter agrees with
   the sound-end counter on the C6 (21 underruns, 131 ms); on the P4 the
   latter's few late writes (one of 27.9 ms) came with no underrun.

**Increment 6 (2026-12-06)**, evidence in
[`evidence/phase-f-inc6-2026-12-06/`](../../evidence/phase-f-inc6-2026-12-06/checks.txt):

- A 46 ms C6 audio queue (`CONFIG_PRG32_AUDIO_QUEUE_MIN_MS=46` in the C6
  profile, 8 buffers; 23.2 ms before): ten C6 compactions with no late write
  and no underrun ([audio during a compaction](../software/save_abi.md#audio-during-a-compaction)).
  Every sound on the C6 plays up to 46 ms after it is rendered.
- The C6's audio self-test (35 of 35) and 60 s stress tests, with and
  without screenshot load, pass (longest buffer 5.1 ms of 46.4 ms).

**Found while doing it:**

1. The C6's free heap before the stress test is 90,172 bytes against
   97,688 at Phase D increment 17: the four more DMA buffers take 2 KiB and
   the interrupts in IRAM some more, but other increments came between, so
   this is not an A/B.

**Increment 7 (2026-12-06)**, evidence in
[`evidence/phase-f-inc7-2026-12-06/`](../../evidence/phase-f-inc7-2026-12-06/checks.txt):

- `save-audio --cartridge NAME` (or `--slot`) runs a stored cartridge while
  the store compacts, as `soak` does, and checks it stayed loaded and its
  song moved on; `--stress` and a cartridge exclude each other.
- [Compactions under load](../software/save_abi.md#audio-during-a-compaction),
  ten per board and run: with MODDemo playing, no underrun on either board;
  with every voice of the stress test busy, none on the C6 and one on the P4
  (its first compaction; that run's longest buffer took 43 ms, with a 45 to
  50 ms sector erase more than its 64 ms queue). A compaction under load
  takes 2.5 to 3.1 s on the C6 and 4.3 s (MODDemo) to 7.9 s (stress) on the P4.
- The 30-minute [soak](../software/audio_engine.md#soak-with-the-deeper-queues)
  with screenshot load met every limit on both boards: the C6's underrun of
  Phase D increment 18 is gone with its 46 ms queue.

**Found while doing it:**

1. Under load the sound-end counter reports small late writes even where no
   flash operation runs (the idle windows; 243 on the C6 and 7,176 on the P4
   in the soaks), and the underrun interrupt counts none: it is read with
   `underruns`, which `save-audio` already fails on as well.

**Increment 8 (2026-12-06)**, evidence in
[`evidence/phase-f-inc8-2026-12-06/`](../../evidence/phase-f-inc8-2026-12-06/checks.txt):

- The store waits, after each sector it erases and each 4 KiB it copies
  during a compaction, until at most one I2S DMA buffer is free, for at
  most 100 ms ([waiting for a full queue](../software/audio_engine.md#waiting-for-a-full-queue));
  it slept one tick between sectors before. No latency added.
- [Results](../software/save_abi.md#audio-during-a-compaction), twenty
  compactions per board and run: no underrun with no load, with MODDemo,
  or with every voice busy (the P4 twice). The C6 compacts in 1.6 s with no
  load (2.2 s before); the P4 in 3.5 to 3.7 s, and 5.9 to 7.7 s with every
  voice busy. Audio self-tests (35 and 37 of 37) and 60 s stress tests pass.
- `save-audio` fails on underruns and reports the sound-end counter's late
  writes as notes.

**Found while doing it:**

1. Increment 7's single P4 underrun was luck: reflashed with that firmware,
   the P4 counted 14,250 underruns in twenty compactions with every voice
   busy, its saving task running faster than in increment 7 (3.7 against
   6.4 to 7.9 s per compaction).
2. Waiting after erases alone left 820: copying about 99 KiB of live saves
   page by page also stops the audio task.
3. A first version took a write that waited an eighth of a buffer for a full
   queue; on the P4 other tasks interrupt writes, so the wait returned
   early. The free buffers are now counted from the driver's callbacks.

**Increment 9 (2026-12-06)**, evidence in
[`evidence/phase-f-inc9-2026-12-06/`](../../evidence/phase-f-inc9-2026-12-06/checks.txt):

- [`save-matrix`](../software/save_abi.md#every-directed-transfer) copies a
  test save along every directed pair of the running targets it is given
  and checks that each export equals what was imported except the sequence
  and the CRC, and that no other save changed.
- Between the QEMU ESP32-C3 machine, the QEMU ESP32-C6 machine, the C6
  `pcb1` board (HTTP) and the P4 (device protocol): 12 of 12 directed
  transfers equal, in two target orders (the 16 KiB and the empty save
  starting from QEMU once and from the boards once). Before, only P4 to C6,
  C6 to P4 (increment 3) and the C3 machine to the C6 machine (increment 2)
  had been run.
- A real power cut during a compaction is BLOCKED: no supply the host can
  switch off is at hand. A chip reset keeps the flash powered, so the
  golden trace remains the only power-cut check.

**Increment 10 (2026-12-06)**, evidence in
[`evidence/phase-f-inc10-2026-12-06/`](../../evidence/phase-f-inc10-2026-12-06/checks.txt):

- The plan's "wear-aware rate limiting", measured first as agreed:
  [`save-wear`](../software/save_abi.md#flash-wear) reads the store's
  erase count since its format from the bank generation, writes a test save
  until the store compacts, and checks the writes between compactions
  against the rule floor((B - 32 - L) / s).
- On the C6 `pcb1` and the P4, 16 KiB saves (150 writes, 11 compactions)
  and 1 KiB saves (600 writes, 2 compactions): 14 and 229 writes between
  compactions on both boards, exactly the rule. No firmware change.

**Found while doing it:**

1. Nothing limits the write rate: by the rule, a 1 KiB save written 60
   times a second takes a sector to 100,000 erase cycles (the usual SPI NOR
   rating, not checked for these chips) in 8.8 days, once a second in 1.5
   years, once a minute in 87 years. A 16 KiB save rewritten without a pause
   (about 7 writes a second on the C6) gets there in about 4 days.
2. The stores of the two boards are at generations 195 (C6) and 251 (P4)
   after these runs: about 98 and 126 erases per sector, nearly all from
   the Phase F tests.

**Increment 11 (2026-12-06)**, evidence in
[`evidence/phase-f-inc11-2026-12-06/`](../../evidence/phase-f-inc11-2026-12-06/checks.txt):

- A write or import equal to the slot's stored save (length, schema,
  timestamp, payload read back from flash) returns 0 without a flash write
  and keeps the stored sequence ([flash wear](../software/save_abi.md#flash-wear));
  the store counts it in the new `skipped` counter (SAVE_LIST and
  `GET /api/saves`, additive). ABI unchanged.
- A fourth golden save trace, `save_skip.txt`; the other 105 vectors
  unchanged.
- `save-wear --same`: 200 writes of one 16 KiB save, 199 skipped and no
  compaction on the C6 `pcb1` and the P4; with a new payload every write,
  still 14 writes between compactions.

**Found while doing it:**

1. `save-wear` wrote empty test saves that were all equal, so the store
   skipped them; it now gives every write its own schema too.
2. A compaction at `save-wear`'s first write copies no test save, so the
   next interval holds one write more (15 against 14 on both boards when
   their banks were nearly full); the tool now expects each interval from
   its own compaction.

**Increment 12 (2026-12-06)**, evidence in
[`evidence/phase-f-inc12-2026-12-06/`](../../evidence/phase-f-inc12-2026-12-06/checks.txt):

- The limit on changed writes, chosen after increment 10's measurements: a
  cartridge's changed write of a slot less than 1000 ms
  (`PRG32_SAVE_MIN_INTERVAL_MS`) after that slot's last write returns the
  new `PRG32_SAVE_ERR_BUSY` (-8), writes nothing, and is counted in the new
  `busy` counter (SAVE_LIST and `GET /api/saves`, additive)
  ([minimum time between writes](../software/save_abi.md#minimum-time-between-writes)).
  Equal writes are compared first and never refused; host imports and
  deletes are not limited.
- Feature bit `PRG32_FEATURE_SAVE_MIN_INTERVAL` (`1 << 21`) with no new
  table entry: the ABI stays 1.16, hash `0x61cd4735`.
- A fifth golden save trace, `save_interval.txt`, on a controlled clock; the
  older traces run with the limit off and are unchanged (107 vectors).
- In QEMU the `save_data` demo's coin save took one of two A presses 300 ms
  apart (`busy` 1) and the next press 1.8 s later; both boards report the
  bit, and `save-wear` (imports) still finds 229 writes of 1 KiB between
  compactions.

**Found while doing it:**

1. The choice offered was "ABI 1.17"; a feature bit without table entries
   keeps the version and hash, as `audio_long_samples` and
   `audio_mod_extended` did, so cartridges built for 1.16 keep loading and
   a cartridge that needs the limit requires the bit.
2. With the limit, one cartridge can still change all nine slots every
   second at its 64 KiB quota: about a week to 100,000 cycles by the
   increment 10 rule. The limit bounds the rate, not the lifetime.
3. The first `save-wear` run on the C6 stopped at an HTTP time-out: the
   board had restarted (uptime 36 s, then 10 s at a later reading, with no
   cartridge running, at the setup menu). The rerun passed, and the board
   did not restart again in the next 40 minutes (console recordings of 90,
   240 and 420 s, then 20 minutes reading its uptime over HTTP). The cause
   was not found; no reset reason was captured.

**Increment 13 (2026-12-06)**, evidence in
[`evidence/phase-f-inc13-2026-12-06/`](../../evidence/phase-f-inc13-2026-12-06/checks.txt):

- The plan's SDK serialization helpers, in this repository because the
  cartridge SDK headers are here: `prg32_save_data.h`, a writer and a reader
  of little-endian fields with no padding, bounds-checked, header only (C99,
  no C library), not in the ABI
  ([save data helpers](../software/save_abi.md#save-data-helpers)); the host
  side in `prg32/save/fields.py`.
- `tests/test_save_data.py` compiles the header for the host with strict
  warnings, AddressSanitizer and UndefinedBehaviorSanitizer, and checks every
  field against the host side.
- The `save_data` demo and the framework manual's example use the helpers
  instead of writing C variables and structs; the demo's bytes are
  unchanged, and in QEMU its new build read the counters the increment 12
  build stored. No firmware change, so no board build or flash.

**Found while doing it:**

1. The increment 12 roadmap placed the SDK helpers in other repositories;
   the cartridge SDK (`components/prg32/include`, `prg32 cartridge build`) is
   in this one.
2. The framework manual's example wrote a C struct, the platform-dependent
   save the plan rules out.

**Increment 14 (2026-12-07)**, evidence in
[`evidence/phase-f-inc14-2026-12-07/`](../../evidence/phase-f-inc14-2026-12-07/checks.txt):

- The ESP32-C6 restarts of increment 12, chased as asked. From that
  session's record: three restarts, at about 30 s and 70 s after a flash and
  8 minutes later; the first came right after the first compaction of a
  `save-wear` run (the bank went from generation 217 to 218, and the
  compaction count since boot was 0 again), the second with nothing running,
  the third a minute after a console recording ended. No console was
  recording at any of them, and the firmware reported no reset reason.
- Repeated with the console recorded: 12 `save-wear` runs back to back (24
  compactions, heap steady), then three cycles of flashing the C6 and
  running `save-wear` at once, as in increment 12, each recorded for 7
  minutes from the boot: no restart, every run passed.
- So that the next one says why: the platform primitive
  `prg32_port_reset_reason()` names `esp_reset_reason()`, logged at boot
  and reported as `reset_reason` in `GET /api/runtime` and with `uptime_ms`
  in HELLO's `runtime` (additive). `save-wear` prints the board's uptime and
  reset reason before and after a run, fails a run during which the board
  restarted, and after a run that stopped waits for the board and says
  whether and why it restarted; `soak` names the reason in its restart row.
  After each flash both boards report `POWERON`.

**Found while doing it:**

1. The increment 12 restarts were not reproduced; their cause stays open.
   The firmware's own restart (the A+B+DOWN hotkey) would now show as `SW`,
   a watchdog as `INT_WDT`, `TASK_WDT` or `WDT`, a crash as `PANIC`, and a
   supply dip as `BROWNOUT`.
2. A flash through the USB-UART bridge's reset line reads as `POWERON`, the
   same as a power cycle.

**Increment 15 (2026-12-07)**, evidence in
[`evidence/phase-f-inc15-2026-12-07/`](../../evidence/phase-f-inc15-2026-12-07/checks.txt):

- Asked to check the store's limits on the targets (the golden trace had
  checked them on the host only). A probe on QEMU filled the store to the
  byte (15 saves of 16 KiB and one of 14,560 bytes) and then could delete
  none of the 16 saves: every delete, from a cartridge or a host, returned
  `PRG32_SAVE_ERR_FULL`, because its 112-byte deletion record did not fit
  even after a compaction, which still counted the save being deleted.
  Nothing short of erasing the partition would have freed that store.
- Fixed in `prg32_save.c`: a delete with no room for its record leaves the
  save out of a compaction instead, atomic as every compaction is (the new
  bank's header is the last operation), and counted in the store counter
  `full_deletes` (SAVE_LIST and `GET /api/saves`, additive). The golden
  trace `save_full.txt` deletes from a full store as a cartridge and as a
  host, across reboots, and cuts power before each of the 1,034 flash
  operations of such a delete: every cut recovered. The fixed firmware
  freed the blocked QEMU store (all 16 saves deleted).
- `save-limits` (`prg32 {qemu,esp32c6,esp32p4} save-limits`): 13 malformed
  imports refused with their reasons and no flash work, the 64 KiB quota to
  the byte, a store filled to the byte and deleted from twice, and the
  64-save limit; 52 checks, its test saves deleted and other saves
  unchanged. Passed on QEMU (4 runs, one with two other applications'
  saves), the C6 `pcb1` over HTTP and the P4 over the device protocol (3
  runs each, the P4's two saves kept).

**Found while doing it:**

1. The full-store delete above. The golden "storage full" scenario had left
   14,672 bytes free, so it never met it.
2. A full store also refuses an overwrite, even a smaller one, because the
   previous save stays until the new one is committed; that is by design
   and now documented ([a full store](../software/save_abi.md#a-full-store)).
3. QEMU started without `PRG32_QEMU` ran Espressif QEMU 9.0.0, which the CLI
   warns drops interrupts: a `save-limits` run stopped with a protocol
   request unanswered and left 11 test saves (deleted afterwards). On QEMU
   9.2.2 built from source all runs passed. The input trace fix's QEMU runs
   earlier today also used 9.0.0; they passed.

**Next increments:** a power cut once a switched supply is at hand; the
reason of a C6 restart if one comes back; then PRG32-QT and PRG32-iOS (with
`save-matrix` against them, the same limit, `fields.py`'s layout, the HELLO
runtime fields, and a full store that still deletes) and the Construction
Kit in their own repositories (Phase G).

## Platform Alignment (2026-12-07)

Evidence: [`evidence/platform-alignment-2026-12-07/`](../../evidence/platform-alignment-2026-12-07/checks.txt).
A check across the five targets, not a phase increment.

- **Free heap while playing**: at least 110 KiB on the ESP32-C6 and 140 KiB on
  the ESP32-P4 in every Store game that uses no tiles
  ([memory](../hardware/memory.md#free-heap-while-playing)); three
  allocations that games left behind fixed
  ([heap a game leaves behind](../hardware/memory.md#heap-a-game-leaves-behind)).
  Tile games and a multiplayer room use about 10 to 12 KB of that while
  they run.
- **Whole Store on five targets**: the 36 portable cartridges run on QEMU,
  the C6 `pcb1`, the P4, PRG32-Qt and PRG32-iOS; the two legacy ones are
  refused, or panic on the C6 as before
  ([whole-Store check](../cartridge_store/cartridge_store.md#whole-store-check-2026-12-07)).
  Pompeii 2.2.1 (renderer at `-O2`) walks at 14 to 16.6 frames per second on
  the C6; it is committed in its own repository and not yet on the Store.
  Entomo is the slowest Store game on the C6 (8.1 frames per second).
- **Multiplayer**: one Poing Wall room with QEMU, the C6, the P4, two
  PRG32-Qt consoles and PRG32-iOS; the P4 now joins as `esp32p4`
  ([five targets](../software/multiplayer_protocol.md#five-targets-in-one-room-2026-12-07)).
- **PRG32-Qt** (`development` `beb269c`) and **PRG32-iOS** (`development`
  `8b33217`) pin the firmware at `d57c705`; Qt provides the MOD `EFx`
  feature bit with the firmware audio engine, iOS knows it and does not
  provide it.
- **Open**: QEMU's one-time 32.6 KB after Galleria; the USB HID restart has
  not run on a device that produces transfer errors.

## Working Order

1. Phase A first: fixtures for ABI offsets, framebuffer hashes, input traces,
   and `AUD0` output, then HAL extraction with the C6 and QEMU code as defaults.
2. Settle the common ISA and the target-neutral package question before any
   new cartridge is built for P4.
3. Bring up P4 only on verified hardware, recording the board revision and the
   pin and resource matrix in [hardware](../hardware/README.md) (increment 1:
   [`p4devkit1_ili9341`](../hardware/profiles/p4devkit1_ili9341.md)).
4. Update the documents each phase touches, and the
   [documentation matrix](../../evidence/docs-matrix.md), in the same change.
