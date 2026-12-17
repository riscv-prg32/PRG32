# PRG32 Hardware Documentation

Welcome to the PRG32 Hardware documentation. This guide serves as the central index and architectural reference for building physical PRG32 consoles using solderless breadboards, DIY stripboards, or the reference PCB design.

For PCB fabrication files and Fritzing designs, please see the [PCB Reference Design](../pcb/README.md).

![PRG32 breadboard prototype with the ESP32-C6 centered across the breadboard, display above it, joystick and buttons at the front, and stereo audio components at the sides](images/prg32-breadboard-prototype.svg)

*Breadboard prototype using the reference landscape layout and common ground distribution.*

---

> [!IMPORTANT]
> **Architectural Requirement: Single Source of Truth for Pin Setups**
> Individual component documentation files in this directory (`audio.md`, `joystick.md`, `ili9341.md`, `rgb_led.md`, etc.) **must NEVER contain physical pin setups, GPIO numbers, or pinout tables**.
> All GPIO pin configurations, schematics, and wiring tables are maintained exclusively in the [**`profiles/`**](profiles/README.md) directory and their corresponding build fragment files in `profiles/sdkconfig.pins.*`.

> [!NOTE]
> **The ESP32-P4 is a supported target**, built from this same firmware
> tree. The supported board is the Waveshare ESP32-P4-Module DEV-KIT (chip
> revision v1.3, 16 MB flash) with the [`p4devkit1_ili9341`](profiles/p4devkit1_ili9341.md)
> profile; what it supports, and what it does not cover yet, is listed in
> [ESP32-P4](../usage/esp32p4.md). No P4 bill of materials exists yet.

## Component Hardware Guides

PRG32 hardware documentation is organized into modular guides covering each subsystem:

| Subsystem | Documentation Guide | Description |
|---|---|---|
| **Display** | [**ILI9341 SPI TFT Guide**](ili9341.md) | 2.8" SPI TFT (320x240 landscape), 3.3V logic, high-speed SPI wiring, and active-high backlight control. |
| **Display (ESP32-P4)** | [**HDMI through the LT8912B**](lt8912b_hdmi.md) | MIPI-DSI to DVI bridge for an HDMI monitor (800x600 with the console doubled, or 1280x720 with it tripled between bars); profiles `p4devkit1_lt8912b` and `p4pc_olimex_hdmi` (the Olimex ESP32-P4-PC's onboard bridge); not covered by the support status yet. |
| **Audio** | [**Audio Hardware Guide**](audio.md) | MAX98357A I2S DAC/Amp, mono and stereo channel modes, SD/MODE 390 kΩ resistor divider, speaker safety, the ESP32-P4 ES8311 codec, and the optional UDA1334A stereo DAC (`--audio uda1334`). |
| **Joysticks & Controls** | [**Joystick & Input Guide**](joystick.md) | 5-way digital navigation joystick (`breadboard1`), KY-023 2-axis analog thumbstick read by ADC one-shot conversions (`breadboard2`), buttons A/B (plus C/D on `breadboard1` and `breadboard2`, and L/R bumpers on `breadboard2` only), and hardware shortcuts. |
| **RGB LED** | [**Onboard RGB LED Guide**](rgb_led.md) | WS2812 addressable LED driver API, pin allocation considerations, and status/visualizer integration. |
| **Memory** | [**Memory Architecture Guide**](memory.md) | ESP32-C6 SRAM partitions (IRAM, DRAM, LP SRAM), cartridge RAM windows, the ESP32-P4's PSRAM, and build/runtime memory profiling tools. |
| **USB Game Controllers** | [**USB Game Controllers (ESP32-P4)**](usb_gamepad.md) | USB HID gamepads and joysticks on the ESP32-P4's USB host port (one joypad checked on the board): report descriptor mapping, button table, limits. |
| **USB Keyboards and Mice** | [**USB Keyboards and Mice (ESP32-P4)**](usb_keyboard_mouse.md) | USB HID keyboards (the QEMU keys) and mice (movement as the stick axes) on the same port (a mouse and a wireless receiver checked on the board). |
| **microSD Card** | [**microSD Card (ESP32-P4)**](sd_card.md) | Cartridges on a FAT32 card: run from the card, copy to a slot, Store downloads, and a folder for each cartridge's files (the ABI 1.19 file calls); not yet run with a card. |
| **Multiplayer / External** | [**External Controllers & Multiplayer**](external_controllers.md) | Local single-player architecture, Wi-Fi multi-console multiplayer, and input packet synchronization. |
| **Hardware Profiles** | [**Pin Profiles Directory**](profiles/README.md) | Complete comparison and wiring tables for [`breadboard1`](profiles/breadboard1.md), [`breadboard2`](profiles/breadboard2.md), [`pcb1`](profiles/pcb1.md), [`prg32-pad`](profiles/prg32-pad.md), and the ESP32-P4 [`p4devkit1_ili9341`](profiles/p4devkit1_ili9341.md) [`p4devkit1_lt8912b`](profiles/p4devkit1_lt8912b.md), and [`p4pc_olimex_hdmi`](profiles/p4pc_olimex_hdmi.md). |
| **Bill of Materials** | [**Where to Buy & Sourcing Guide**](where_to_buy.md) | Central parts list, component specifications, and direct Amazon search links across 23 countries. |
| **Availability** | [**Hardware Availability**](availability.md) | What fits the PRG32 specification and third-party boards that may fit. The University of Naples "Parthenope" has no agreement with any seller. |

---

## Breadboard Layout & Physical Assembly

In the reference breadboard build:
- The **ESP32-C6** sits horizontally across the central breadboard divider trench.
- Its two header rows occupy opposite terminal-strip halves, ensuring each pin has four accessible tie-points and preventing cross-row shorts.
- The **ILI9341 Display** sits above the MCU, facing the user in landscape orientation.
- The **Joystick and Action Buttons (A & B)** are positioned at the bottom edge for comfortable hand placement.
- The **MAX98357A Audio Amplifiers** flank the board on the left and right, routing directly to the speakers.

### Breadboard Power Distribution

> [!CAUTION]
> **DO NOT INTERCHANGE 3.3V AND 5V RAILS.**
> The analog joystick potentiometers, display logic, and ESP32-C6 GPIOs use **3.3V only**. Supplying 5V to the analog inputs or display pins will permanently damage the ESP32-C6 microcontroller.

| Breadboard Rail | Voltage | Connected Subsystems |
|---|---:|---|
| **Upper Blue Rail** | **GND** | ESP32-C6 GND, ILI9341 GND, joystick ground, button grounds |
| **Upper Red Rail** | **3.3V** | ESP32-C6 3V3, ILI9341 VCC, analog joystick potentiometer VCC |
| **Lower Blue Rail** | **GND** | Both MAX98357A GND pins (bridged to upper blue rail) |
| **Lower Red Rail** | **5V** | ESP32-C6 5V (VBUS) and both MAX98357A VIN pins |

### Assembly Steps

1. **Disconnect Power**: Disconnect USB cables and any external power sources before placing components.
2. **Mount the MCU**: Place the ESP32-C6 horizontally across the center trench. Verify that pin rows occupy distinct terminal strips.
3. **Bridge Ground Rails**: Install a jumper bridging the upper blue rail to the lower blue rail (e.g. at column 61) so the display, MCU, controls, and amplifiers share a unified ground plane.
4. **Wire 3.3V Logic**: Connect the upper red rail exclusively to ESP32-C6 3V3, display VCC, and (if using `breadboard2`) analog joystick potentiometer VCC.
5. **Wire 5V Audio**: Connect the lower red rail to ESP32-C6 5V / VBUS and the MAX98357A VIN pins.
6. **Wire Signals**: Connect signals according to the active hardware profile guide ([`breadboard1`](profiles/breadboard1.md) or [`breadboard2`](profiles/breadboard2.md)).

---

## Hardware Pin Profiles & Software Selection

PRG32 completely decouples physical GPIO numbers from Kconfig defaults. All pin configurations are maintained as modular profiles in `profiles/sdkconfig.pins.*`.

### Active Profiles

- **`breadboard1`**: First breadboard using the digital 5-way navigation joystick, the display harness with reset wired to the ESP32-C6 EN pin, buttons A/B/C/D (no L/R bumpers), and I2S audio. Full pinout and wiring tables are detailed in [`breadboard1.md`](profiles/breadboard1.md).
- **`pcb1`**: Soldered PCB with the digital 5-way joystick (P1 DOWN on GPIO13, the native USB D+ line), display, and I2S audio. Full pinout, schematic, and board layout are detailed in [`pcb1.md`](profiles/pcb1.md).
- **`breadboard2`**: Second breadboard using the KY-023 analog joystick read by the ADC, updated display harness with the display reset wired to the ESP32-C6 EN pin, buttons A/B/C/D, L/R bumpers, and I2S audio. Full pinout and wiring tables are detailed in [`breadboard2.md`](profiles/breadboard2.md).
- **`prg32-pad`**: The PRG32-pad handheld PCB with the `breadboard2` pins, a 3.2-inch display, stereo audio, the RGB LED on GPIO8, a microSD socket (CS on GPIO16, firmware support planned), and USB-C with Li-ion charging. Full pinout, schematic, and power distribution are detailed in [`prg32-pad.md`](profiles/prg32-pad.md).
- **`p4devkit1_ili9341`** (ESP32-P4): Waveshare ESP32-P4-Module DEV-KIT with the ILI9341, an analog joystick whose click reads as A, buttons A to D, no START button, and the onboard ES8311 codec. Built only with `python3 -m prg32 esp32p4 build`. Full pinout in [`p4devkit1_ili9341.md`](profiles/p4devkit1_ili9341.md).
- **`p4devkit1_lt8912b`** (ESP32-P4, desktop mode, contributed and not covered by the support status yet): the same DEV-KIT with an HDMI monitor through an LT8912B MIPI-DSI bridge, a USB keyboard or controller instead of a joystick and buttons, and the onboard ES8311 codec. Built only with `python3 -m prg32 esp32p4 build -p p4devkit1_lt8912b`. Full pinout in [`p4devkit1_lt8912b.md`](profiles/p4devkit1_lt8912b.md).
- **`p4pc_olimex_hdmi`** (ESP32-P4, supported since 2026-12-14: HDMI picture and headphone sound confirmed on the board): the Olimex ESP32-P4-PC with its onboard LT8912B HDMI output, the ES8311 codec on the headphone jack, Ethernet, the microSD socket, and the device protocol on its USB-C (USB Serial/JTAG) port; no joystick, no buttons, no Wi-Fi, and its USB-A ports sit behind a hub, run at full speed, where a full-speed keyboard and mouse receiver is found and a low-speed controller is not read yet. Pins read from the Olimex Rev.C schematic. Built only with `python3 -m prg32 esp32p4 build -p olimex_none_esp32p4pc_lt8912b_es8311`. Full pinout in [`p4pc_olimex_hdmi.md`](profiles/p4pc_olimex_hdmi.md).

### Compiling for a Specific Profile

```bash
# List the profile IDs, their chip, and their former names
python3 -m prg32 esp32c6 pins

# Build specifying the profile ID (the former names still work)
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_max98357a
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard2_esp32c6devkit_ili9341_max98357a

# Build and flash directly to your board
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard2_esp32c6devkit_ili9341_max98357a && python3 -m prg32 esp32c6 flash
```

You can also choose the profile interactively in `idf.py menuconfig`:
`Component config` -> `PRG32 Framework` -> `PRG32 Board Configuration` -> `Hardware Pin Profile`.

---

## Hardware Troubleshooting & Verification

- **Terminal Continuity**: Ensure jumper wires connect to an unused hole in the **exact same vertical 5-hole group** as the target MCU pin. Never assume continuity across the center trench.
- **Midpoint Power Rail Breaks**: Some breadboards split power rails halfway along their length (marked by a physical break in the colored stripes). If present, install short jumper bridges across the midpoint split.
- **Pre-Power Verification**: Before inserting USB power, use a digital multimeter in continuity / resistance mode:
  1. Confirm zero resistance between the upper and lower blue GND rails.
  2. Confirm open circuit (infinite resistance) between the 3.3V red rail and GND.
  3. Confirm open circuit between the 5V red rail and GND.
  4. Confirm open circuit between the 3.3V rail and the 5V rail.
