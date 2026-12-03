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

Checked on the bring-up board on 2026-12-03
([evidence](../../evidence/phase-b-inc1-2026-12-03/checks.txt)):

| Area | State |
|---|---|
| Boot, serial console, capability line | Works: `target=esp32p4 cores=2 display=ili9341 ... exec=0x4ff40000+131072 ... rate=16000` |
| Device protocol over UART0 (USB-UART bridge) | Works: HELLO, upload, run, key, save commands |
| Native execution of portable cartridges | Works: `poing`, `devicedemo`, `bachdemo`, `blackjack`, `performancetest`, `save_data`, all built for the ESP32-C6 |
| Repeated hot replacement | Works: 25 uploads and runs in a row, no reset |
| Malformed cartridges | Refused (bad CRC, truncated, bad magic, empty), and the device keeps answering |
| Cartridge saves | Work: saved slots survive a hard reset |
| ILI9341 display | Initializes at 20 MHz; the picture has not been confirmed by a person yet |
| ES8311 audio | The codec initializes (16 kHz, MCLK 4.096 MHz); the sound has not been confirmed by a person yet |
| Joystick and buttons | Initialize and read at boot; not yet exercised by hand |
| Legacy absolute-import cartridges | Do not run: they are bound to the ESP32-C6 window address `0x408023a0` |
| Wi-Fi, Store, multiplayer, scores | Not available: the P4 has no radio, and ESP-Hosted is not integrated yet. **SETUP > WIFI SETUP** shows a screen saying so, with BACK |
| Ethernet, PSRAM, MIPI-DSI panel, USB HID | Not started |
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
python3 -m prg32 esp32p4 save-list --port PORT
```

These are the [`esp32c6`](tooling.md#esp32c6-soc-tasks-esp32c6) device
protocol commands with `--port` required; `upload` reads the window size from
`build-esp32p4/sdkconfig`. The board has no START button: menus accept with A,
and START can be pressed remotely as above.

Opening the port must not toggle DTR and RTS one at a time: on this bridge
that resets the board. The PRG32 tools keep the operating system's line
state.

## Differences from the ESP32-C6

- **Execution window**: in `.bss` at `0x4ff40000`, 128-byte aligned, kept
  coherent by data-cache write-back and instruction-cache invalidate
  ([platform primitives](../software/platform_port.md)).
- **Display clock**: 20 MHz SPI, the maximum from the crystal clock source.
- **Audio**: ES8311 codec at 16 kHz by default; the MAX98357A on the header is
  a menuconfig option ([profile](../hardware/profiles/p4devkit1.md)).
- **No network**: no SoftAP upload, Wi-Fi setup, Store, scores, or
  multiplayer transport.

## Related Documentation

- [p4devkit1 profile](../hardware/profiles/p4devkit1.md): pins and wiring
- [Tooling](tooling.md): every CLI command
- [Roadmap](../roadmap/README.md): Phase B status and findings
