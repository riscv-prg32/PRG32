# PRG32 Hardware Pin Profiles

PRG32 completely decouples GPIO pin assignments from hardcoded Kconfig defaults. All physical hardware pin assignments are defined exclusively in profile configuration files located in `profiles/sdkconfig.pins.*`.

This directory contains detailed wiring diagrams, schematics, and pinout tables for each supported physical hardware configuration profile.

Every profile file is one firmware, named by a profile ID,
`<brand>_<carrier>_<board>_<video>_<audio>`
([profile IDs](../../usage/profiles.md#profile-ids)). The IDs of one piece of
hardware differ only in the audio device, so they share one document here,
which keeps the hardware's former profile name (`pcb1.md` documents
`prg32_pcb1_esp32c6devkit_ili9341_max98357a` and
`prg32_pcb1_esp32c6devkit_ili9341_uda1334a`).

## Available Profiles

| Document (former name) | Profile IDs | Description | Display Pinout | Controller / Input | Audio |
|---|---|---|---|---|---|
| [`breadboard1`](breadboard1.md) | `prg32_breadboard1_esp32c6devkit_ili9341_max98357a`, `prg32_breadboard1_esp32c6devkit_ili9341_uda1334a` | First breadboard, digital joystick, no L/R bumpers | ILI9341 SPI (CS: GPIO9, DC: GPIO10, RST: ESP32-C6 EN pin) | 5-way digital navigation joystick (discrete GPIO switches: UP 0, DOWN 1, LEFT 22, RIGHT 21, START/SELECT 20) + buttons A (18), B (19), C (11), D (3) | MAX98357A I2S (BCLK: 4, LRCLK: 15, DIN: 23); UDA1334A option |
| [`breadboard2`](breadboard2.md) | `prg32_breadboard2_esp32c6devkit_ili9341_max98357a`, `prg32_breadboard2_esp32c6devkit_ili9341_uda1334a` | Second breadboard with analog joystick | ILI9341 SPI (CS: GPIO9, DC: GPIO10, RST: ESP32-C6 EN pin) | 2-axis analog thumbstick (ADC1 one-shot mode on GPIO0, GPIO1) + buttons A (18), B (19), C (11), D (3), L (21), R (22), START/SELECT (20); `CONFIG_PRG32_ENABLE_LR_BUTTONS=y` | MAX98357A I2S (BCLK: 4, LRCLK: 15, DIN: 23); UDA1334A option |
| [`p4devkit1_ili9341`](p4devkit1_ili9341.md) | `waveshare_none_esp32p4devkit_ili9341_es8311`, `waveshare_none_esp32p4devkit_ili9341_uda1334a` | ESP32-P4 (supported): Waveshare ESP32-P4-Module DEV-KIT; ESP32-P4 builds only | ILI9341 SPI at 27 MHz (SCLK 4, MOSI 5, CS 6, DC 3, RST 2, BL 1) | Analog joystick (ADC1 on GPIO21, GPIO22; click on GPIO23 reads as A) + buttons A (33), B (46), C (47), D (48); no START | Onboard ES8311 codec (I2C 7/8, MCLK 13, BCLK 12, WS 10, DOUT 9, PA 53); MAX98357A or UDA1334A option (BCLK 20, WS 27, DIN 32) |
| [`p4devkit1_lt8912b`](p4devkit1_lt8912b.md) | `waveshare_none_esp32p4devkit_lt8912b_es8311`, `waveshare_none_esp32p4devkit_lt8912b_uda1334a` | ESP32-P4 desktop mode (contributed, not covered by the support status): DEV-KIT with an HDMI monitor through an LT8912B MIPI-DSI bridge; ESP32-P4 builds only | HDMI through the LT8912B (MIPI-DSI 2 lanes; bridge I2C SDA 7, SCL 8, shared with the ES8311), 1280x720 with the console tripled between bars | No joystick or buttons (`CONFIG_PRG32_JOYSTICK_NONE=y`): USB keyboard or controller | Onboard ES8311 codec (I2C 7/8, MCLK 13, BCLK 12, WS 10, DOUT 9, PA 53); MAX98357A or UDA1334A option (BCLK 20, WS 27, DIN 32) |
| [`p4pc_olimex_hdmi`](p4pc_olimex_hdmi.md) | `olimex_none_esp32p4pc_lt8912b_es8311` | ESP32-P4 (supported since 2026-12-14: HDMI picture and sound confirmed on the board): Olimex ESP32-P4-PC with its onboard LT8912B HDMI output; pins from the Olimex Rev.C schematic; device protocol on the USB-C (USB Serial/JTAG) port; no Wi-Fi; ESP32-P4 builds only | HDMI through the onboard LT8912B (MIPI-DSI 2 lanes; bridge I2C SDA 7, SCL 8, shared with the ES8311 and the HDMI DDC), 1280x720 with the console tripled between bars | No joystick or buttons (`CONFIG_PRG32_JOYSTICK_NONE=y`); the USB-A ports sit behind a hub, run at full speed (`CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY`), where a full-speed keyboard and mouse receiver is found and a low-speed controller is not read; otherwise input comes from the device protocol KEY message | Onboard ES8311 codec on the headphone jack (I2C 7/8, MCLK 13, BCLK 12, WS 10, DOUT 9, no PA); no I2S header pins, so no UDA1334A |
| [`pcb1`](pcb1.md) | `prg32_pcb1_esp32c6devkit_ili9341_max98357a`, `prg32_pcb1_esp32c6devkit_ili9341_uda1334a` | Soldered PCB, no L/R bumpers | ILI9341 SPI (DC: GPIO8, RST: GPIO9) | 5-way digital navigation joystick (discrete GPIO switches on GPIO3, 13, 18, 19, 20) + buttons A (21), B (22) | MAX98357A I2S (BCLK: 4, LRCLK: 11, DIN: 23); UDA1334A option |
| [`prg32-pad`](prg32-pad.md) | `prg32_pad_esp32c6devkit_ili9341_max98357a`, `prg32_pad_esp32c6devkit_ili9341_uda1334a` | PRG32-pad handheld PCB (breadboard2 ABI) | ILI9341 3.2" SPI, no touch (CS: GPIO9, DC: GPIO10, RST: ESP32-C6 EN pin); microSD CS on GPIO16 (reserved) | 2-axis analog thumbstick (ADC1 one-shot mode on GPIO0, GPIO1) + buttons A (18), B (19), C (11), D (3), L (21), R (22), START/SELECT (20); `CONFIG_PRG32_ENABLE_LR_BUTTONS=y`; RGB LED on GPIO8 | Two MAX98357A, stereo (BCLK: 4, LRCLK: 15, DIN: 23); UDA1334A option |
| [`maypad32`](maypad32.md) | `may_maypad32_esp32c6devkit_ili9341_max98357a` | MAYpad32 by MAY (Mad About You); pins of `breadboard2` as stated on 2026-12-17, not checked on a MAYpad32 | ILI9341 2.8" SPI (CS: GPIO9, DC: GPIO10, RST: ESP32-C6 EN pin) | 2-axis analog thumbstick (ADC1 one-shot mode on GPIO0, GPIO1) + buttons A (18), B (19), C (11), D (3), L (21), R (22), START/SELECT (20) | MAX98357A I2S (BCLK: 4, LRCLK: 15, DIN: 23) |

The chip, not the profile, sets the number of cartridge slots: every ESP32-C6
profile has eight (`cart0` to `cart7`) and every ESP32-P4 profile has 32
(`cart0` to `cart31`), with the first eight at the same flash offsets
([cartridge slots](../../software/cartridges.md#cartridge-slots)).

Only profiles with wired bumpers turn on `CONFIG_PRG32_ENABLE_LR_BUTTONS`
(off by default; see [configuration](../../usage/configuration.md#l-and-r-bumper-buttons)).

Profiles named `breadboardN` describe solderless breadboard builds; their
parts are listed in the [bill of materials](../where_to_buy.md). Profiles named
`pcbN` describe boards that are already soldered and have no purchasing list.

## Selecting a Profile

### Via PRG32 CLI
```bash
# List all profile IDs and their former names
python3 -m prg32 esp32c6 pins

# Build with a specific profile ID (the former names still work)
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_max98357a
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard2_esp32c6devkit_ili9341_max98357a
python3 -m prg32 esp32c6 build --pin-profile prg32_pcb1_esp32c6devkit_ili9341_max98357a

# An external UDA1334A stereo DAC on the profile's I2S pins: its _uda1334a ID
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_uda1334a

# ESP32-P4 profiles build only with the esp32p4 command
python3 -m prg32 esp32p4 build --pin-profile waveshare_none_esp32p4devkit_ili9341_es8311
python3 -m prg32 esp32p4 build --pin-profile waveshare_none_esp32p4devkit_lt8912b_es8311
python3 -m prg32 esp32p4 build --pin-profile olimex_none_esp32p4pc_lt8912b_es8311
```

### Via Menuconfig
1. Run `idf.py menuconfig`.
2. Navigate to `Component config` -> `PRG32 Framework` -> `PRG32 Board Configuration` -> `Hardware Pin Profile`.
3. Choose a profile ID; the ESP32-P4 IDs are shown only for the ESP32-P4 target.

> [!NOTE]
> Hardware profiles only define the pins for their active joystick subsystem:
> - In digital joystick profiles (`CONFIG_PRG32_JOYSTICK_DIGITAL=y`), analog ADC pins (`CONFIG_PRG32_PIN_JOYSTICK_X/Y`) are not required and omitted.
> - In analog joystick profiles (`CONFIG_PRG32_JOYSTICK_ANALOG=y`), discrete digital directional pins (`CONFIG_PRG32_PIN_BTN_UP/DOWN/LEFT/RIGHT`) are not required and omitted.
> The firmware automatically inspects the active joystick type flag and only reads the relevant pins.

## Writing a Pin Profile Document

Every piece of hardware has exactly one document here, named after its
former profile name (`pcb1.md`) or, for hardware added since the IDs, its
carrier (`maypad32.md`). It covers every profile ID of that hardware, which
differ only in the audio device, and every profile file names it in its
`# Hardware document:` line. A reader must be able to build, wire, or debug
that hardware from this one document alone.

### Rules

1. **Self-contained.** Write out every pin, wiring table, and power connection
   in full. Never describe a profile as differences from another profile and
   never send the reader to another profile for wiring. Link component guides
   only for behavior (driver internals, API, thresholds), not for pins.
2. **Matches the pin file exactly.** Every GPIO in the document equals the
   value in each `profiles/sdkconfig.pins.<id>` it documents. Options the file leaves out are
   documented with their Kconfig default (for example
   `CONFIG_PRG32_PIN_BUZZER=-1`). Unused signals are shown as
   `Not wired (-1)`, never omitted.
3. **One place for pins.** GPIO numbers and pinout tables belong only in these
   documents and the pin files. Component guides (`audio.md`, `joystick.md`,
   `ili9341.md`, ...) describe behavior and link here.
4. **Figures show this profile.** Embed a schematic or breadboard figure whose
   wires match this profile's pins, stored in
   [`docs/hardware/images/`](../images/). Never reuse another profile's figure
   when any drawn pin differs. Caption where the figure comes from (Fritzing
   export, edited SVG) and its revision.
5. **Breadboard vs PCB.** `breadboardN` documents include breadboard power
   rails and assembly steps; their parts go in the
   [bill of materials](../where_to_buy.md). `pcbN` documents include the board
   layout, power nets, and pre-power checks instead, and never add parts to
   the bill of materials.
6. **Warn about pin hazards** in a `[!WARNING]` block near the top: native USB
   D-/D+ (GPIO12/GPIO13), pins shared with onboard parts (the DevKitC-1 WS2812
   on GPIO8), 3.3V-only inputs such as ADC pins.

### Required Sections

Use this order and these headings:

| Section | Content |
|---|---|
| `# PRG32 Hardware Pin Profile: <Name>` | Intro naming the profile IDs and their pin files, then the figure and any `[!WARNING]` |
| `## Overview` | Target, board, display, input, buttons, audio, RGB LED, and configuration profile, one line each |
| `## Board Layout` (PCB) | Component placement on each side |
| `## Pinout and Wiring` | One `###` table per subsystem: display, controls, audio (mono and stereo), RGB LED; columns start with `ESP32-C6 GPIO` |
| `### GPIO Usage Summary` | Every exposed GPIO with its function or `Free` |
| `## Breadboard Power Distribution & Assembly` (breadboard) or `## Power Distribution` (PCB) | Rails or nets, voltages, connections; assembly steps or pre-power checks |
| `## Profile File` | The settings of the `profiles/sdkconfig.pins.<id>` files and the defaults they rely on |
| `## Software & Build Selection` | `python3 -m prg32 esp32c6 build --pin-profile <id>` for each ID, the direct `idf.py` command, and the exact menuconfig entry |
| `## History` (optional) | Commits that shaped the profile and when to choose it |
| `## Related Documentation` | Component guides for behavior |

### Adding a Profile

1. Choose the ID ([profile IDs](../../usage/profiles.md#profile-ids)); a new
   brand, carrier, board, display, or audio value is added to that table and
   to `FIELDS` in `tests/test_profile_ids.py`.
2. Create `profiles/sdkconfig.pins.<id>`, starting with the header the other
   files have (the fields and the `# Hardware document:` line), setting
   `CONFIG_PRG32_PIN_PROFILE_<ID>=y` and
   `CONFIG_PRG32_PIN_PROFILE_NAME="<id>"`, and its
   `PRG32_PIN_PROFILE_<ID>` choice and `PRG32_DEFAULT_PIN_PROFILE` default in
   [`components/prg32/Kconfig`](../../../components/prg32/Kconfig). A
   profile for another chip also gets a `depends on IDF_TARGET_<CHIP>` line
   and an entry in `PIN_PROFILE_TARGETS` (`prg32/utilities/pin_profiles.py`),
   so the other builds refuse it. Another audio device of existing hardware
   is a copy of its file that differs only in the audio lines.
3. Write `<name>.md` following the rules above, or add the ID to the existing
   document of that hardware, and add it to
   [Available Profiles](#available-profiles).
4. Update the profile lists in the [hardware overview](../README.md),
   [usage profiles](../../usage/profiles.md#built-in-pin-profiles),
   `PROFILE_DESCRIPTIONS` in `tools/prg32_firmware_release.py`, and the
   [repository structure](../../repository_structure.md). An ESP32-P4
   profile joins the CI matrix in `.github/workflows/ci.yml`; a released one
   joins `.github/workflows/release.yml`.
5. For a `breadboardN` profile, update the [bill of materials](../where_to_buy.md).
