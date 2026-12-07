# ESP32-P4 (Bring-Up)

> [!IMPORTANT]
> The ESP32-P4 is in bring-up ([Phase B](../roadmap/README.md#phase-b-progress)),
> **not a supported target**. This page describes what the firmware tree
> builds and what ran on one board. Nothing here counts as supported until
> its requirement is PASS in the
> [traceability matrix](../../evidence/traceability.md).

The ESP32-P4 builds from the same ESP-IDF project as the ESP32-C6 and QEMU, into
its own `build-esp32p4/` directory. There is one pin profile,
[`p4devkit1`](../hardware/profiles/p4devkit1.md) (Waveshare ESP32-P4-Module
DEV-KIT). Cartridges are not built per target: the portable (`abi-table`)
cartridges built for the ESP32-C6 run on the P4 unchanged.

## What Works and What Does Not

Checked on the bring-up board on 2026-12-03 and 2026-12-04
([evidence](../../evidence/phase-b-inc1-2026-12-03/checks.txt)):

| Area | State |
|---|---|
| Boot, serial console, capability line | Works: `target=esp32p4 cores=2 display=ili9341 ... exec=0x4ff40000+131072 ... rate=48000` |
| Device protocol over UART0 (USB-UART bridge) | Works: HELLO, upload, run, key, save commands |
| Native execution of portable cartridges | Works: `poing`, `devicedemo`, `bachdemo`, `blackjack`, `performancetest`, `save_data`, all built for the ESP32-C6. The same `poing` file also runs on an ESP32-C6 `pcb1` board with firmware built from the same source ([same source](../software/platform_port.md#one-source-for-every-target)) |
| Repeated hot replacement | Works: 25 uploads and runs in a row, no reset |
| Malformed cartridges | Refused (bad CRC, truncated, bad magic, empty), and the device keeps answering |
| Cartridge saves | Work: saved slots survive a hard reset. A compaction (3.7 s) counts no underrun: the profile's 64 ms audio queue (`CONFIG_PRG32_AUDIO_QUEUE_MIN_MS`) outlasts one 4 KiB sector erase of this flash (about 45 ms), and every sound plays up to 64 ms after it is rendered. With MODDemo playing it counts none either, and with every voice of the stress test busy none since the store waits for a full audio queue between flash operations (Phase F increment 8; compactions then take 5.9 to 7.7 s) ([audio during a compaction](../software/save_abi.md#audio-during-a-compaction)). Its saves copy to and from both QEMU machines and the C6 `pcb1` board, equal except the sequence ([every directed transfer](../software/save_abi.md#every-directed-transfer), increment 9) |
| ILI9341 display | Works at 27 MHz from the system PLL: picture confirmed by a person on 2026-12-03; the flicker seen next to an ESP32-C6 came from powering the backlight from a GPIO: it should take 3V3 through a switch on GPIO1; the bring-up board drives it from GPIO1 directly for now and flickers ([profile](../hardware/profiles/p4devkit1.md#display-ili9341-spi-tft)) |
| ES8311 audio | Works at 48 kHz since Phase D increment 11: MCLK 12.288 MHz from the audio PLL, 47997 output frames per host second measured over 20 s, 0 underruns with 32 voices and HTTP load ([evidence](../../evidence/phase-d-inc11-2026-12-04/checks.txt)); a person heard the `bachdemo` clean at 48 kHz on 2026-12-04 ([listening](../../evidence/listening-2026-12-05/checks.txt)). At 16 kHz (MCLK 4.096 MHz) a person confirmed clean `bachdemo` sound on 2026-12-03, after the crystal-derived clock had given noise and distortion ([audio](../hardware/audio.md#esp32-p4-es8311-codec-bring-up)) |
| Joystick and buttons | Initialize and read at boot; not yet exercised by hand |
| Legacy absolute-import cartridges | Do not run: they are bound to the ESP32-C6 window address `0x408023a0` |
| Wi-Fi through the ESP32-C6 companion | Works for scanning: the P4 drives the C6 over SDIO (ESP-Hosted), and **SETUP > WIFI SETUP** lists the networks ([below](#wi-fi-through-the-esp32-c6), [evidence](../../evidence/p4-wifi-hosted-2026-12-03/checks.txt)). On 2026-12-04 the board joined its stored network at boot, served the HTTP API, and browsed and installed a cartridge from the Store ([evidence](../../evidence/p4-wifi-join-2026-12-04/checks.txt)). Scores, multiplayer, and the SoftAP upload page have not been tried on the board yet |
| Ethernet | The IP101 PHY answers and the driver starts at boot ([Ethernet](network.md#ethernet)); no cable was connected, so link, DHCP, and services are not tried |
| PSRAM | 32 MB, passes ESP-IDF's memory test in a separate probe; not enabled in PRG32 |
| USB HID game controllers | Works with one controller: with the USB jumper on HOST, The A500 Mini Joypad in USB-A port 1 (next to Ethernet) gives every direction and button by its labels (2026-12-04, [evidence](../../evidence/p4-usb-hid-2026-12-04/checks.txt)); ports 2 to 4 sit behind the CH334 hub and are not used; other pads use the generic table, checked only on a computer ([USB game controllers](../hardware/usb_gamepad.md)) |
| USB HID keyboards and mice | Work with a wired mouse and a wireless keyboard-and-mouse receiver in USB-A port 1 (2026-12-05, [evidence](../../evidence/p4-usb-kbm-2026-12-05/checks.txt)): keyboards press the QEMU keys, mouse movement drives the axes; not every key and button tried ([USB keyboards and mice](../hardware/usb_keyboard_mouse.md)) |
| Bluetooth LE keyboards, mice, controllers | The host starts and scans through the DEV-KIT's ESP32-C6 with its factory firmware (2026-12-07, [evidence](../../evidence/ble-p4-2026-12-07/checks.txt)); no device has been paired, so reading one is not tried ([Bluetooth LE HID](../hardware/ble_hid.md)) |
| MIPI-DSI panel, microSD | Not started |
| QEMU | No ESP32-P4 machine build ([QEMU](qemu.md)) |

## Build

```bash
python3 -m prg32 esp32p4 build              # p4devkit1 is the default profile
python3 -m prg32 esp32p4 build -s -k        # incremental: keep target and sdkconfig
```

`esp32p4 build` takes the same options as `esp32c6 build` (`-s`, `-k`,
`-d`, `-p`). It uses `profiles/sdkconfig.defaults`,
`profiles/sdkconfig.defaults.esp32p4`, and the pin profile. A pin profile
names GPIOs of one chip, so `esp32p4 build -p pcb1` and
`esp32c6 build -p p4devkit1` are refused, and a refused build leaves
`build-esp32p4/` as it was.

The P4 build needs `idf-component-manager` 2.4 or later. Older versions, such
as 2.1.2 in the `espressif/idf:v5.4.1` image, stop with
`Environment variable "CONFIG" is not set`: esp_wifi_remote allows any
esp_hosted from 2.11 on, and the `$CONFIG{...}` rules of esp_hosted 3.1.0 are
read while the dependencies are solved, even though PRG32 keeps esp_hosted
below 3.0. Upgrade it in ESP-IDF's environment, as the CI job does:
`python3 -m pip install "idf-component-manager>=2.4,<3"`
([troubleshooting](troubleshooting.md#toolchain-and-environment-issues)).

## Find the Port and Flash

The DEV-KIT's USB-UART bridge (WCH CH343) carries UART0: the console, the
device protocol, and esptool all use it. The bridge cannot be told from other
serial devices, so every command that talks to the board takes `--port`.

```bash
python3 -m prg32 esp32p4 ports
python3 -m prg32 esp32p4 flash --port /dev/cu.usbmodemXXXX
```

`flash` writes the bootloader, the partition table, and the firmware; esptool
resets the board into download mode by itself. Cartridge slots, scores, and
saves are kept. `--monitor` opens `idf.py monitor` afterwards (needs a
terminal).

The partition table is the ESP32-C6 one, so slots and saves sit at the same
offsets. A board that ran other firmware before may hold anything there:
erase the slot and save region once (`esptool.py --chip esp32p4 -p PORT
erase_region 0x210000 0x1A0000`) before the first PRG32 boot.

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
python3 -m prg32 esp32p4 ble pair --url http://<board> --seconds 20
```

These are the [`esp32c6`](tooling.md#esp32c6-soc-tasks-esp32c6) device
protocol commands with `--port` required (`soak` uses the board's HTTP server
instead, see [Board Soak Test](../software/audio_engine.md#board-soak-test), and so
does `input-latency`, see [input latency](../hardware/usb_keyboard_mouse.md#input-latency), and `input-hotplug`, see [hotplug](../hardware/usb_keyboard_mouse.md#hotplug), `input-keys` and `input-mouse`, see [checking the mouse](../hardware/usb_keyboard_mouse.md#checking-the-mouse), and `ble`, see [Bluetooth LE HID](../hardware/ble_hid.md#pairing); `connectivity` uses both, see [Wi-Fi and USB together](../hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together)); `upload` reads the window size from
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
  a menuconfig option ([profile](../hardware/profiles/p4devkit1.md)). The P4 build mixes 32 voices, the C6 and
  QEMU 8 ([voices and reserves](../software/audio_engine.md#voices-and-reserves)).
- **Wi-Fi through a companion chip**: the radio is the DEV-KIT's ESP32-C6,
  reached over SDIO ([below](#wi-fi-through-the-esp32-c6)); Bluetooth LE
  goes over the same link ([Bluetooth LE HID](../hardware/ble_hid.md)).

## Wi-Fi Through the ESP32-C6

The ESP32-P4 has no radio. The DEV-KIT carries an ESP32-C6 module that runs
Espressif's ESP-Hosted coprocessor firmware. The P4 firmware includes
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

## Related Documentation

- [p4devkit1 profile](../hardware/profiles/p4devkit1.md): pins and wiring
- [Tooling](tooling.md): every CLI command
- [Roadmap](../roadmap/README.md): Phase B status and findings
