# ESP32-P4

> [!IMPORTANT]
> The ESP32-P4 is a **supported PRG32 target** (since 2026-12-07), built
> with the same-source approach: one firmware tree, one ESP-IDF project, and
> one source list for the ESP32-C6, the ESP32-P4, and QEMU, and one cartridge
> file for all of them. The supported board is the Waveshare
> ESP32-P4-Module DEV-KIT with the [`p4devkit1_ili9341`](../hardware/profiles/p4devkit1_ili9341.md)
> pin profile, whose ID is `waveshare_none_esp32p4devkit_ili9341_es8311` since 2026-12-17
> ([profile IDs](profiles.md#profile-ids)); the names below are the former
> names, which the tools still accept. The [support status](#support-status) below lists what the
> support covers, each with its evidence, and what it does not cover yet.

The ESP32-P4 builds from the same ESP-IDF project as the ESP32-C6 and QEMU, into
its own `build-esp32p4/` directory. The `esp32c6` (`pcb1`) and `esp32p4`
(`p4devkit1_ili9341`) builds compile the same source files; targets differ only in
Kconfig defaults, `profiles/`, component requirements, and the
[platform primitives](../software/platform_port.md#one-source-for-every-target)
(`tests/test_single_source.py` keeps it so). Cartridges are not built per
target: the portable (`abi-table`) cartridges built for the ESP32-C6 run on
the P4 unchanged, with the same [ABI 1.17](../software/abi.md) table, hash,
and feature bits, and the whole Cartridge Store ran on it on 2026-12-07
([whole-Store check](../cartridge_store/cartridge_store.md#whole-store-check-2026-12-07)).

## Support Status

| Area | Supported | Requirement and evidence |
|---|---|---|
| Native execution of portable cartridges, hot replacement, malformed images refused, safe unloading | Yes | P4-01 PASS ([Phase B](../../evidence/phase-b-inc1-2026-12-03/checks.txt), [completion](../../evidence/phase-b-completion-2026-12-03/checks.txt)) |
| Dual-core runtime: cartridge on core 0, audio on core 1 | Yes | P4-01, AUD-03 ([core allocation](../software/firmware_architecture.md#tasks-and-core-allocation)) |
| ILI9341 display, 320x200 indexed framebuffer | Yes | GFX-01 ([display](#differences-from-the-esp32-c6)) |
| ES8311 audio at 48 kHz, 32 voices, MOD player | Yes | AUD-01 to AUD-03 ([audio](#esp32-p4-features)) |
| Analog joystick and buttons of `p4devkit1_ili9341` | Yes | [profile](../hardware/profiles/p4devkit1_ili9341.md) |
| USB HID game controllers, keyboards, and mice on USB-A port 1 | Yes | IN-01 PASS, IN-02 ([controllers](../hardware/usb_gamepad.md), [keyboards and mice](../hardware/usb_keyboard_mouse.md)) |
| Saves and `.prg32sav` export and import | Yes | SAVE-01, SAVE-02 ([save ABI](../software/save_abi.md)) |
| Wi-Fi through the ESP32-C6 companion: join, HTTP API, Store, scores, multiplayer | Yes | NET-01 ([Wi-Fi](#wi-fi-and-bluetooth-through-the-esp32-c6), [multiplayer](../software/multiplayer_protocol.md)) |
| Device protocol over the USB-UART bridge | Yes | [commands](#upload-run-and-control) |
| Bluetooth and Bluetooth LE | **No**: removed from the plan and the firmware on 2026-12-07 | [below](#bluetooth) |
| USB hubs (DEV-KIT ports 2 to 4 behind the CH334 hub) | **Not covered yet** | [limits](../hardware/usb_gamepad.md#limits) |
| Ethernet link, DHCP, and services | **Not covered yet**: the PHY and driver start, no cable test | [Ethernet](network.md#ethernet) |
| PSRAM (32 MB) as a separate heap for transfer buffers and Wi-Fi | Yes, since 2026-12-13 | [PSRAM on the ESP32-P4](../hardware/memory.md#psram-on-the-esp32-p4), [evidence](../../evidence/psram-c6-p4-test-2026-12-13/checks.txt) |
| HDMI monitor through an LT8912B MIPI-DSI bridge (profile `p4devkit1_lt8912b`, no joystick) | **Not covered yet**: contributed in pull request 63, builds (CI, local `p4devkit1_lt8912b` build); on 2026-12-16 a person saw a stable 800x600 picture on a 16:9 TV, which stretched it to 16:9, and the picture in proportion at 1280x720, the profile's mode since then; on 2026-12-25 the user reported picture and sound (UDA1334A) good with the [faster flush](../hardware/lt8912b_hdmi.md#frame-time) ([record](../../evidence/frame-gap-2026-12-25/board-p4-hdmi.txt)) | [HDMI through the LT8912B](../hardware/lt8912b_hdmi.md), [profile](../hardware/profiles/p4devkit1_lt8912b.md), [record](../../evidence/pr63-lt8912b-2026-12-13/checks.txt), [test card](../../evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt) |
| Olimex ESP32-P4-PC (profile `p4pc_olimex_hdmi`): onboard LT8912B HDMI, ES8311 on the headphone jack, device protocol on USB-C (USB Serial/JTAG); no Wi-Fi; its USB-A ports are behind a hub, run at full speed, where a full-speed keyboard and mouse receiver is found and a low-speed controller is not read | Yes, since 2026-12-14: pins from the Olimex Rev.C schematic; boots, upload and run over USB-C, and a person saw the HDMI picture and heard the headphone sound with MODDemo running. Its microSD card and Ethernet cable are not tried | [profile](../hardware/profiles/p4pc_olimex_hdmi.md), [record](../../evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt) |
| 32 cartridge slots, `cart0` to `cart31` (ESP32-C6 and QEMU: 8) | Yes, since 2026-12-15: HELLO reports 32 on the Olimex ESP32-P4-PC, a game stored in `cart31` runs, and flashing kept `cart0` to `cart7`, scores and saves byte for byte | [cartridge slots](../software/cartridges.md#cartridge-slots), [record](../../evidence/p4-32-slots-2026-12-15/checks.txt) |
| microSD card: cartridges on the card, Store downloads to it, the ABI 1.19 file calls | **Not covered yet**: built and boots with an empty socket; not run with a card | [microSD card](../hardware/sd_card.md), [evidence](../../evidence/p4-microsd-2026-12-13/checks.txt) |
| MIPI-DSI panel, PPA acceleration | **Not covered yet** | GFX-02 ([roadmap](../roadmap/README.md#phase-c-progress)) |
| Updating the companion C6's ESP-Hosted firmware | **Not covered yet** | [below](#wi-fi-and-bluetooth-through-the-esp32-c6) |
| Legacy absolute-import cartridges | **No**: bound to an ESP32-C6 window address (`0x408023a0` with ESP-IDF v5.4) | [ABI compatibility](../agents/cartridge_abi_compatibility.md) |
| A QEMU ESP32-P4 machine | **No** | [QEMU](qemu.md) |
| ESP32-P4 chip revision 3.0 and later | **No**: the firmware is built for chip revisions below 3.0, the DEV-KIT's v1.3 | [chip revision](#chip-revision) |

## ESP32-P4 Features

What the P4 adds over the ESP32-C6, from the same source:

- **Dual-core RISC-V.** Two HP cores (`rv32imafc` with Espressif's `xesppie`
  extension, 360 MHz on the v1.3 chip) against the C6's one 160 MHz core.
  The main task, which runs the cartridge, is pinned to core 0 and the audio
  task to core 1 (`CONFIG_PRG32_AUDIO_TASK_CORE_1`); the services float
  between the two. The cartridge lock and the instruction-cache invalidate
  of both cores keep a replacement safe while the other core runs. Details:
  [firmware architecture](../software/firmware_architecture.md#tasks-and-core-allocation).
- **USB host.** The USB-OTG port runs as a USB host
  (`CONFIG_PRG32_USB_HID`, P4 only): game controllers, keyboards, and mice
  press the same buttons and move the same axes as the built-in controls,
  keyboards type text for `prg32_read_key()`, and mice move
  `prg32_read_mouse()` ([USB game controllers](../hardware/usb_gamepad.md),
  [USB keyboards and mice](../hardware/usb_keyboard_mouse.md)). The ESP32-C6
  has no USB host; there the device protocol uses its USB Serial/JTAG port.
- **ESP32-P4 DEV-KIT pin profile.** [`p4devkit1_ili9341`](../hardware/profiles/p4devkit1_ili9341.md)
  is the default profile of `esp32p4 build`: ILI9341 on SPI,
  an analog joystick whose click reads as A, buttons A to D, the onboard
  ES8311 codec (a MAX98357A on the header as an option), and the board's
  ESP32-C6 companion for Wi-Fi. It builds only for the P4, and the P4 build
  refuses the C6 profiles.
- **Audio.** 32 voices instead of 8, and the ES8311 codec at 48 kHz from the
  audio PLL, fed by the portable engine's 22050 Hz output through the
  resampler ([portable audio engine](../software/firmware_architecture.md#portable-audio-engine),
  [MOD player](../software/firmware_architecture.md#mod-player)). A MOD
  module may have up to 32 channels on the P4, 8 on the C6.
- **Memory and flash.** 16 MB of flash and 32 cartridge slots, `cart0` to
  `cart31`, against the C6's eight; the P4 partition table starts with the
  C6 one, so the first eight slots and the saves keep their offsets
  ([cartridge slots](../software/cartridges.md#cartridge-slots)). More internal SRAM: 143,996 to 153,884 B of heap free while a
  Store game plays, against about 113 KB on the C6
  ([free heap while playing](../hardware/memory.md#free-heap-while-playing)).
- **Networking.** Wi-Fi through the DEV-KIT's ESP32-C6 companion over SDIO
  ([below](#wi-fi-and-bluetooth-through-the-esp32-c6)); an Ethernet MAC with
  the board's IP101 PHY (driver only, see the support status).

## Measured on the Board

Checked on the `p4devkit1_ili9341` board on 2026-12-03 and 2026-12-04, and in the
later increments linked from each row
([evidence](../../evidence/phase-b-inc1-2026-12-03/checks.txt)):

| Area | State |
|---|---|
| Boot, serial console, capability line | Works: `target=esp32p4 cores=2 display=ili9341 ... exec=0x4ff40000+131072 ... rate=48000` |
| Device protocol over UART0 (USB-UART bridge) | Works: HELLO, upload, run, key, save commands |
| Native execution of portable cartridges | Works: `poing`, `devicedemo`, `bachdemo`, `blackjack`, `performancetest`, `save_data`, all built for the ESP32-C6. The same `poing` file also runs on an ESP32-C6 `pcb1` board with firmware built from the same source ([same source](../software/platform_port.md#one-source-for-every-target)) |
| Repeated hot replacement | Works: 25 uploads and runs in a row, no reset |
| Malformed cartridges | Refused (bad CRC, truncated, bad magic, empty), and the device keeps answering |
| Cartridge saves | Work: saved slots survive a hard reset. A compaction (3.7 s) counts no underrun: the profile's 64 ms audio queue (`CONFIG_PRG32_AUDIO_QUEUE_MIN_MS`) outlasts one 4 KiB sector erase of this flash (about 45 ms), and every sound plays up to 64 ms after it is rendered. With MODDemo playing it counts none either, and with every voice of the stress test busy none since the store waits for a full audio queue between flash operations (Phase F increment 8; compactions then take 5.9 to 7.7 s) ([audio during a compaction](../software/save_abi.md#audio-during-a-compaction)). Its saves copy to and from both QEMU machines and the C6 `pcb1` board, equal except the sequence ([every directed transfer](../software/save_abi.md#every-directed-transfer), increment 9) |
| ILI9341 display | Works at 27 MHz from the system PLL: picture confirmed by a person on 2026-12-03; the flicker seen next to an ESP32-C6 came from powering the backlight from a GPIO: it should take 3V3 through a switch on GPIO1; the bring-up board drives it from GPIO1 directly for now and flickers ([profile](../hardware/profiles/p4devkit1_ili9341.md#display-ili9341-spi-tft)) |
| ES8311 audio | Works at 48 kHz since Phase D increment 11: MCLK 12.288 MHz from the audio PLL, 47997 output frames per host second measured over 20 s, 0 underruns with 32 voices and HTTP load ([evidence](../../evidence/phase-d-inc11-2026-12-04/checks.txt)); a person heard the `bachdemo` clean at 48 kHz on 2026-12-04 ([listening](../../evidence/listening-2026-12-05/checks.txt)). At 16 kHz (MCLK 4.096 MHz) a person confirmed clean `bachdemo` sound on 2026-12-03, after the crystal-derived clock had given noise and distortion ([audio](../hardware/audio.md#esp32-p4-es8311-codec)) |
| Joystick and buttons | Initialize and read at boot; the joystick's rest position is measured at boot ([profile](../hardware/profiles/p4devkit1_ili9341.md#controls-analog-joystick--buttons)) |
| Legacy absolute-import cartridges | Do not run: they are bound to an ESP32-C6 window address (`0x408023a0` with ESP-IDF v5.4) |
| Wi-Fi through the ESP32-C6 companion | Works: the P4 drives the C6 over SDIO (ESP-Hosted), and **SETUP > WIFI SETUP** lists the networks ([below](#wi-fi-and-bluetooth-through-the-esp32-c6), [evidence](../../evidence/p4-wifi-hosted-2026-12-03/checks.txt)). On 2026-12-04 the board joined its stored network at boot, served the HTTP API, and browsed and installed a cartridge from the Store ([evidence](../../evidence/p4-wifi-join-2026-12-04/checks.txt)). On 2026-12-07 every Store cartridge ran and one Poing Wall room joined the P4 (as `esp32p4`) with the other four targets ([evidence](../../evidence/platform-alignment-2026-12-07/checks.txt)). The SoftAP upload page has not been tried on the board |
| Ethernet | The IP101 PHY answers and the driver starts at boot ([Ethernet](network.md#ethernet)); no cable was connected, so link, DHCP, and services are not tried |
| PSRAM | 32 MB, enabled since 2026-12-13 as a separate heap that only explicit requests use: large transfer buffers, cartridges run from the microSD card, Wi-Fi and lwIP buffers ([PSRAM on the ESP32-P4](../hardware/memory.md#psram-on-the-esp32-p4)). The board suites passed at 20 MHz; since 2026-12-14 the firmware sets 200 MHz (an experimental feature in ESP-IDF v5.4, a plain choice in v5.5), which has not yet run on the board |
| USB HID game controllers | Works with one controller: with the USB jumper on HOST, The A500 Mini Joypad in USB-A port 1 (next to Ethernet) gives every direction and button by its labels (2026-12-04, [evidence](../../evidence/p4-usb-hid-2026-12-04/checks.txt)); ports 2 to 4 sit behind the CH334 hub and are not used; other pads use the generic table, checked only on a computer ([USB game controllers](../hardware/usb_gamepad.md)) |
| USB HID keyboards and mice | Work with a wired mouse and a wireless keyboard-and-mouse receiver in USB-A port 1 (2026-12-05, [evidence](../../evidence/p4-usb-kbm-2026-12-05/checks.txt)): keyboards press the QEMU keys, mouse movement drives the axes; not every key and button tried ([USB keyboards and mice](../hardware/usb_keyboard_mouse.md)) |
| microSD card | Built in since 2026-12-13 ([microSD card](../hardware/sd_card.md)); with an empty socket the board boots and reports `NO CARD`; no card was available, so mounting, reading and writing are not tried |
| MIPI-DSI panel | Not started |
| QEMU | No ESP32-P4 machine build ([QEMU](qemu.md)) |

## Build

```bash
python3 -m prg32 esp32p4 build              # default profile waveshare_none_esp32p4devkit_ili9341_es8311
python3 -m prg32 esp32p4 build -s -k        # incremental: keep target and sdkconfig
```

`esp32p4 build` takes the same options as `esp32c6 build` (`-s`, `-k`,
`-d`, `-p`, `--audio`). It uses `profiles/sdkconfig.defaults`,
`profiles/sdkconfig.defaults.esp32p4`, and the pin profile; `--audio uda1334`
picks the profile's `_uda1334a` ID
([UDA1334A stereo DAC](../hardware/audio.md#uda1334a-stereo-dac)). A pin profile
names GPIOs of one chip, so `esp32p4 build -p pcb1` and
`esp32c6 build -p waveshare_none_esp32p4devkit_ili9341_es8311` are refused, and a refused build leaves
`build-esp32p4/` as it was.

CI builds every ESP32-P4 profile on each push and pull request: the
`esp-idf-p4-build` job builds `waveshare_none_esp32p4devkit_ili9341_es8311`, and the
`esp-idf-p4-profiles` job builds `olimex_none_esp32p4pc_lt8912b_es8311`,
`waveshare_none_esp32p4devkit_lt8912b_es8311`, and the two `_uda1334a` DEV-KIT profiles in
parallel. The release workflow publishes `waveshare_none_esp32p4devkit_ili9341_es8311` and
`olimex_none_esp32p4pc_lt8912b_es8311` ([firmware releases](firmware_releases.md#olimex-esp32-p4-pc)).

### Chip revision

The bring-up DEV-KIT's ESP32-P4 reports chip revision v1.3 at boot
([boot console](../../evidence/phase-b-inc1-2026-12-03/p4_boot_console.txt)).
ESP-IDF v5.5, which PRG32 builds with, treats revisions below 3.0 and from
3.0 on as two incompatible families: by default it builds for revision v3.1
and later, and its bootloader refuses an older chip. The ESP32-P4 defaults
(`profiles/sdkconfig.defaults.esp32p4`) therefore set
`CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y`, which builds for revisions below 3.0,
and keep v5.4's minimum revision, v0.1 (`CONFIG_ESP32P4_REV_MIN_1=y`): with
v0.0 ESP-IDF would also lower the flash clock from 80 to 40 MHz.
Such a firmware does not run on a revision 3.x chip; no such board has been
tried, so there is no profile for one ([record](../../evidence/esp-idf-v5.5-2026-12-14/checks.txt)).

The P4 build needs `idf-component-manager` 2.4 or later; ESP-IDF v5.5.6
installs 2.5.3. Older versions, such as 2.1.2 in ESP-IDF v5.4.1 and its
`espressif/idf:v5.4.1` image, stop with
`Environment variable "CONFIG" is not set`: esp_wifi_remote allows any
esp_hosted from 2.11 on, and the `$CONFIG{...}` rules of esp_hosted 3.1.0 are
read while the dependencies are solved, even though PRG32 keeps esp_hosted
below 3.0. Upgrade it in ESP-IDF's environment, as the CI job does:
`python3 -m pip install "idf-component-manager>=2.4,<3"`
([troubleshooting](troubleshooting.md#toolchain-and-environment-issues)).

## Find the Port and Flash

To flash a published release instead of a build of your own, use the
stand-alone flasher with `--profile waveshare_none_esp32p4devkit_ili9341_es8311 --port PORT`
([firmware releases](firmware_releases.md#esp32-p4-dev-kit)); from `v1.9.0`
every release carries the ESP32-P4 firmware, and releases after `v1.9.x` also
carry `p4pc_olimex_hdmi`, named `olimex_none_esp32p4pc_lt8912b_es8311` from the first release after
2026-12-17 ([Olimex ESP32-P4-PC](firmware_releases.md#olimex-esp32-p4-pc)).

The DEV-KIT's USB-UART bridge (WCH CH343) carries UART0: the console, the
device protocol, and esptool all use it. The bridge cannot be told from other
serial devices, so every command that talks to the board takes `--port`.
The Olimex ESP32-P4-PC ([`p4pc_olimex_hdmi`](../hardware/profiles/p4pc_olimex_hdmi.md))
has no bridge: its USB-C connector is the chip's own USB Serial/JTAG port, as
on an ESP32-C6 board, and carries the console, the device protocol
(`CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG`), and esptool. `esp32p4 ports` lists
it under "Espressif USB Serial/JTAG ports"; it still needs `--port`, since an
ESP32-C6 shows the same USB IDs.

```bash
python3 -m prg32 esp32p4 ports
python3 -m prg32 esp32p4 flash --port /dev/cu.usbmodemXXXX
```

`flash` writes the bootloader, the partition table, and the firmware; esptool
resets the board into download mode by itself. Cartridge slots, scores, and
saves are kept. `--monitor` opens `idf.py monitor` afterwards (needs a
terminal).

The partition table (`profiles/partitions_prg32_p4.csv`) starts with the
ESP32-C6 rows, so `cart0` to `cart7`, scores and saves sit at the same
offsets, and adds `cart8` to `cart31` after them. A board that ran other
firmware before may hold anything there: erase the slot and save region once
(`esptool.py --chip esp32p4 -p PORT erase_region 0x210000 0x4A0000`, which
ends at 0x6B0000) before the first PRG32 boot.

## Upload, Run, and Control

```bash
python3 -m prg32 esp32p4 upload game.prg32 --port PORT --slot cart1 --command run
python3 -m prg32 esp32p4 run --port PORT --slot cart1
python3 -m prg32 esp32p4 key START --port PORT
python3 -m prg32 esp32p4 type "hello" --enter --port PORT
python3 -m prg32 esp32p4 type "hello" --url http://<board>
python3 -m prg32 esp32p4 input-trace --port PORT
python3 -m prg32 esp32p4 input-trace --url http://<board>
python3 -m prg32 esp32p4 save-list --port PORT
python3 -m prg32 esp32p4 save-faults --port PORT
python3 -m prg32 esp32p4 save-audio --url http://<board>
python3 -m prg32 esp32p4 save-wear --port PORT
python3 -m prg32 esp32p4 save-limits --port PORT
python3 -m prg32 esp32p4 audio-selftest --port PORT
python3 -m prg32 esp32p4 audio-stress --port PORT --seconds 60
python3 -m prg32 esp32p4 soak --url http://<board> --minutes 30
python3 -m prg32 esp32p4 input-latency --url http://<board> --seconds 30
python3 -m prg32 esp32p4 input-hotplug --url http://<board> --slot cart7
python3 -m prg32 esp32p4 connectivity --url http://<board> --port PORT --slot cart7
python3 -m prg32 esp32p4 input-keys --url http://<board> --slot cart7
python3 -m prg32 esp32p4 input-mouse --url http://<board> --slot cart7
```

These are the [`esp32c6`](tooling.md#esp32c6-soc-tasks-esp32c6) device
protocol commands with `--port` required (`soak` uses the board's HTTP server
instead, see [Board Soak Test](../software/audio_engine.md#board-soak-test), and so
does `input-latency`, see [input latency](../hardware/usb_keyboard_mouse.md#input-latency), and `input-hotplug`, see [hotplug](../hardware/usb_keyboard_mouse.md#hotplug), `input-keys` and `input-mouse`, see [checking the mouse](../hardware/usb_keyboard_mouse.md#checking-the-mouse); `connectivity` uses both, see [Wi-Fi and USB together](../hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together)); `upload` reads the window size from
`build-esp32p4/sdkconfig`. The board has no START button: menus accept with A,
and START can be pressed remotely as above.

Opening the port must not toggle DTR and RTS one at a time: on this bridge
that resets the board. The PRG32 tools keep the operating system's line
state.

## Differences from the ESP32-C6

- **Execution window**: in `.bss` at `0x4ff40000`, 128-byte aligned, kept
  coherent by data-cache write-back and instruction-cache invalidate
  ([platform primitives](../software/platform_port.md)).
- **Display clock**: 27 MHz SPI, as on the ESP32-C6, from the system PLL (the crystal source stops at 20 MHz).
- **Audio**: ES8311 codec at 48 kHz by default (16 kHz before Phase D increment 11), clocked from the audio PLL,
  fed by the engine's 22050 Hz output resampled to 48 kHz ([output stage](../software/audio_engine.md#output-stage));
  the audio task runs on core 1 ([audio task core](../software/audio_engine.md#audio-task-core)); the MAX98357A on the header is
  a menuconfig option ([profile](../hardware/profiles/p4devkit1_ili9341.md)), and an external UDA1334A stereo DAC on the same
  header pins the profile `waveshare_none_esp32p4devkit_ili9341_uda1334a` (`--audio uda1334`; built but not yet heard on a board;
  [UDA1334A stereo DAC](../hardware/audio.md#uda1334a-stereo-dac)). The P4 build mixes 32 voices, the C6 and
  QEMU 8 ([voices and reserves](../software/audio_engine.md#voices-and-reserves)).
- **Wi-Fi through a companion chip**: the radio is the DEV-KIT's ESP32-C6,
  reached over SDIO ([below](#wi-fi-and-bluetooth-through-the-esp32-c6)).
- **Cartridge slots**: 32 (`cart0` to `cart31`, `profiles/partitions_prg32_p4.csv`)
  instead of 8; `esp32p4 upload --slot` checks the name against that table
  ([cartridge slots](../software/cartridges.md#cartridge-slots)).
- **Cores**: two, with the cartridge on core 0 and the audio on core 1
  ([firmware architecture](../software/firmware_architecture.md#tasks-and-core-allocation)).

## Wi-Fi and Bluetooth Through the ESP32-C6

The ESP32-P4 has no radio. The DEV-KIT carries an ESP32-C6 module, a second
RISC-V chip with its own 2.4 GHz Wi-Fi and Bluetooth LE radios, that runs
Espressif's ESP-Hosted coprocessor firmware. It never runs PRG32 code: to
the P4 it is a network adapter on the SDIO bus
([firmware architecture](../software/firmware_architecture.md#the-esp32-c6-companion-of-the-esp32-p4)). The P4 firmware includes
`espressif/esp_hosted` and `espressif/esp_wifi_remote`
(`components/prg32/idf_component.yml`, ESP32-P4 only): `esp_wifi_remote`
provides the ESP-IDF `esp_wifi` API and forwards each call to the C6, so
PRG32's Wi-Fi code (`prg32_wifi.c`) and the services built on it are the
same as on the ESP32-C6. The versions are the set Waveshare's own
`ESP32-P4-Platform` Wi-Fi example uses: `esp_wifi_remote` 1.6.x and
`esp_hosted` 2.12 or later below 3.0 (2.13.1 resolved on 2026-12-03).

| Link setting | Value | Source |
|---|---|---|
| Bus | SDIO slot 1, 4-bit, 40 MHz | `esp_hosted` defaults for the ESP32-P4, shown in the boot log |
| GPIOs | CLK 18, CMD 19, D0 14, D1 15, D2 16, D3 17 | Same; Waveshare's example keeps the defaults, and the board links with them |
| Companion reset | GPIO 54 | Same |
| Queues | 5 transmit and 5 receive buffers | `profiles/sdkconfig.defaults.esp32p4`: the default of 20 boot-looped this firmware (FreeRTOS refused a task stack outside internal RAM before `app_main`) |

At boot, the log shows the link coming up:

```text
I (4316) transport: Identified slave [esp32c6]
W (4336) transport: Version mismatch: Host [2.13.0] > Co-proc [0.0.0] ==> Upgrade co-proc to avoid RPC timeouts
I (4386) H_API: Transport active
I (8096) prg32_wifi: Wi-Fi scan found 6 networks
```

The C6 on the bring-up board runs the firmware it shipped with, which
reports version 0.0.0 (older than ESP-Hosted's version report). Scanning,
station start and stop, and switching to AP+STA worked with it; Espressif
asks for a C6 firmware that matches the host version, and Waveshare treats
the two as one tested set. Updating the C6 is not done by PRG32 and has not
been done on this board.

ESP-Hosted resets the C6 at every P4 boot and adds about 2 s before the
link is up; the setup menu appears before that. It also costs about 84 KB
of internal RAM, and Ethernet about 33 KB more: 213 KB of heap are free
before a cartridge loads.

What runs where:

| Part | Chip | Role |
|---|---|---|
| `prg32_wifi.c`, HTTP API, Store, scores, multiplayer, metrics | P4 | the same code as on the ESP32-C6 boards |
| `esp_wifi_remote` | P4 | provides the ESP-IDF `esp_wifi` API and forwards each call as an RPC |
| `esp_hosted` (host side) | P4 | the SDIO transport, its tasks and queues (5 transmit and 5 receive buffers) |
| ESP-Hosted coprocessor firmware | C6 | receives the RPCs, runs the Wi-Fi stack and the radio, passes network frames back over SDIO |

### Bluetooth

The C6 module's Bluetooth LE radio is **not used** by PRG32. ESP-Hosted can
carry Bluetooth HCI over the same SDIO link, and a first Phase E increment 16
(2026-12-07) built a Bluetooth LE HID host on it: the link came up with
Bluetooth enabled and the P4 scanned, but no device paired, the image grew
by about 122 KB, and only 83,804 B of heap were left at the setup menu
([evidence](../../evidence/ble-p4-2026-12-07/checks.txt)). The commit was
reverted the same day, and Bluetooth and Bluetooth LE input were removed
from the plan on every target to keep RAM for games
([roadmap](../roadmap/README.md#bluetooth-removed)). The P4 build enables no
Bluetooth option of ESP-Hosted.

## Related Documentation

- [p4devkit1_ili9341 profile](../hardware/profiles/p4devkit1_ili9341.md): pins and wiring
- [Tooling](tooling.md): every CLI command
- [Roadmap](../roadmap/README.md): Phase B status and findings
