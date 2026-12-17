# PRG32 Profiles

PRG32 uses different SDK configuration profiles to adjust how the resident firmware is built. While some profiles adjust the available RAM for uploadable cartridges, others configure the framework for different hardware targets (like the QEMU emulator) or enable runtime features like metrics streaming. The active profile dictates the cartridge size limits, available drawing features, and the target platform.

## Base Profiles

- **Classroom Profile (32 KiB)**: An optional smaller window for builds that
  prioritize resident-runtime heap.
- **Extended Profile (64 KiB)**: An optional window for builds that need 64 KiB
  more free heap than the default; see [64 KiB Profile](#64-kib-profile-sdkconfigdefaultscart_64k).
- **Large Profile (128 KiB)**: The default for physical ESP32-C6 and QEMU builds.
  The stored package limit is also 128 KiB, the size of a cartridge partition.
- **QEMU Emulator Profile**: The default used by QEMU emulator builds (`profiles/sdkconfig.defaults.qemu`). It configures the system for the emulator (using `esp32c3` as the target, enabling the RGB display, UART input, and failure on real hardware) and uses the default 128 KiB cartridge RAM. Use with:
  ```bash
  idf.py -B build-qemu -D SDKCONFIG_DEFAULTS="profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.qemu" set-target esp32c3
  ```

How the firmware keeps as much heap free as possible next to the window is
described in [Maximizing free heap](../hardware/memory.md#maximizing-free-heap).

## Optional Profiles

### 64 KiB Profile (`sdkconfig.defaults.cart_64k`)

This fragment returns to a 64 KiB window and a 64 KiB stored package limit. It
leaves 64 KiB more free heap than the default
([measured figures](../hardware/memory.md#measured-effect)) and also fits QEMU
builds.

```bash
idf.py -B build-esp32c6-64k \
  -D SDKCONFIG_DEFAULTS="profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6;profiles/sdkconfig.defaults.cart_64k;profiles/sdkconfig.pins.prg32_breadboard1_esp32c6devkit_ili9341_max98357a" \
  set-target esp32c6
idf.py -B build-esp32c6-64k build
```

Board uploads check the limit against the firmware's `/api/runtime` or HELLO
response. The setup resource screen reports `CART RAM` so the active profile
can be checked on the board.

## Compatibility of Existing Cartridges

Portable cartridges do not need rebuilding when the window size changes. The
window grows upward from the same start address, `prg32_cart_exec`, and a
portable cartridge calls the firmware only through the ABI table. The firmware
checks only that `mem_size` fits the window. A cartridge built with the 32 KiB
or 64 KiB limit therefore loads unchanged on the 128 KiB default, and cartridges
already stored in the slots stay valid because the partition table is unchanged.
This was checked on 2026-10-30; see the
[validation record](../hardware/memory.md#128-kib-default-validation-2026-10-30).

The reverse does not hold: a cartridge that needs more than 64 KiB is rejected
at upload by firmware with a smaller window. To keep a new cartridge usable on
such firmware, build it with `--cart-ram-kib 64`. Legacy absolute-import
cartridges still need the exact firmware they were linked against.

An existing build directory keeps its old `sdkconfig`. `python3 -m prg32 esp32c6
build` regenerates it, but a direct `idf.py build` in an old directory stays on
64 KiB until `sdkconfig` is deleted. HELLO reports the active size.

## Matching Host Tools to the Profile

Host tools reject a cartridge whose executable memory (`mem_size`: code, data,
and `.bss`) is larger than the target's cartridge RAM window. Portable
`cartridge build` runs and QEMU staging cannot ask a running firmware for
its window, so they choose the limit as follows:

| Command | Limit used |
|---|---|
| `python3 -m prg32 cartridge build` | `--cart-ram-kib`, else 128 KiB (the default large profile) |
| `python3 -m prg32 qemu upload` | `--cart-ram-kib`, else `CONFIG_PRG32_CART_RAM_KIB` from the `sdkconfig` next to `--flash` (normally `build-qemu/sdkconfig`), else 128 KiB |
| `python3 -m prg32 esp32c6 upload` | `cart_ram_size` reported by the board's `/api/runtime` |

`--cart-ram-kib` accepts 16 to 128, the same range as the Kconfig custom
profile. The value in `prg32/utilities/env_variables.py`
(`DEFAULT_CART_RAM_KIB`) must match the Kconfig `PRG32_CART_RAM_KIB` default,
and `DEFAULT_CART_MAX_KIB` must match the `PRG32_CART_MAX_KIB` default.

`PRG32_AUDIO_QUEUE_MIN_MS` (0 by default; 46 in the ESP32-C6 profile, 64 in
the ESP32-P4 profile) makes
the audio DMA queue hold at least that many milliseconds, so that the audio
task may be stopped that long, by a flash erase for example, without old
sound playing; every sound then plays that much later. The common profile
also keeps the I2S and GDMA interrupts in internal RAM
(`CONFIG_I2S_ISR_IRAM_SAFE`, `CONFIG_GDMA_ISR_IRAM_SAFE`). See
[DMA queue](../software/audio_engine.md#output-stage) and
[audio during a compaction](../software/save_abi.md#audio-during-a-compaction).

To keep a cartridge within the classroom profile, build it with the
32 KiB limit:

```bash
python3 -m prg32 cartridge build game.S --out build/game.prg32 \
  --name game --entry-prefix game --cart-ram-kib 32
```

For a QEMU firmware built with the classroom profile, `qemu upload` picks up
32 KiB from `build-qemu/sdkconfig`; pass `--cart-ram-kib 32` when staging into
a flash image with no `sdkconfig` next to it.

## Hardware Pin Profiles

PRG32 completely decouples GPIO pin assignments from Kconfig defaults to avoid duplication:
- **No Pin Duplication in Kconfig**: Pin numbers are not hardcoded or defaulted in `components/prg32/Kconfig`. All GPIO options in Kconfig default to `-1`.
- **Single Source of Truth**: All physical hardware pin assignments are defined exclusively in profile fragment files under `profiles/sdkconfig.pins.*`.
- **Automatic Merging**: When a named profile (like `prg32_breadboard1_esp32c6devkit_ili9341_max98357a`) is selected, the build system automatically merges its profile file into the build configuration via `SDKCONFIG_DEFAULTS`, overriding the `-1` placeholders.
- **Custom Mode**: If and only if the `Custom Profile` mode is activated in `menuconfig`, the GPIO numbers configured manually by the user in `menuconfig` and saved in `sdkconfig` are used directly without loading an external profile file.

Builds attempting to compile physical firmware without a pin profile are blocked at three levels:
1. **CMake**: Halts with `message(FATAL_ERROR ...)` if `CONFIG_PRG32_PINS_CONFIGURED` is unset.
2. **C Preprocessor**: Emits `#error` in `main/prg32_config.h` if compiled without a pin profile.
3. **C Runtime**: Halts firmware execution in `prg32_init()` if pins are unconfigured.

### Profile IDs

Each pin profile is one firmware: the file `profiles/sdkconfig.pins.<id>`
holds every setting that build needs, and its ID names the hardware the
image is for, so a firmware can always be matched with its board. An ID
has five fields, joined by underscores (since 2026-12-17):

```text
<brand>_<carrier>_<board>_<video>_<audio>
prg32_pcb1_esp32c6devkit_ili9341_max98357a
```

| Field | Meaning | Values |
|---|---|---|
| `brand` | Who makes or designed the hardware | `prg32`, `may` (MAY, Mad About You), `waveshare`, `olimex` |
| `carrier` | The board the controller sits on: a PRG32 PCB or breadboard, a ready-made board, or `none` when the controller board is used alone | `pcb1`, `breadboard1`, `breadboard2`, `pad` (PRG32-pad), `maypad32`, `none` |
| `board` | The controller board, which also gives the chip | `esp32c6devkit`, `esp32p4devkit`, `esp32p4pc` (Olimex ESP32-P4-PC) |
| `video` | The display | `ili9341` (SPI panel), `lt8912b` (HDMI through the bridge) |
| `audio` | The audio output device | `max98357a` (I2S amplifier), `uda1334a` (I2S stereo DAC), `es8311` (codec on the ESP32-P4 boards) |

The firmware reports its ID as `profile` in the device protocol's
[HELLO](../software/usb_protocol.md#hello-response) (`qemu` for the QEMU
builds), and `python3 -m prg32 esp32c6 upload` prints it. Profiles of
the same brand, carrier, board, and display differ only in their audio
lines; `tests/test_profile_ids.py` checks that, and that every file,
Kconfig entry, and former name agree.

### Built-in Pin Profiles

| Profile ID | Former name | Hardware |
|---|---|---|
| `prg32_breadboard1_esp32c6devkit_ili9341_max98357a` | `breadboard1` | [Breadboard 1](../hardware/profiles/breadboard1.md): ILI9341 (CS GPIO9, DC GPIO10, RST on EN), 5-way digital joystick, A, B, C, D, no L/R, MAX98357A (LRCLK GPIO15) |
| `prg32_breadboard1_esp32c6devkit_ili9341_uda1334a` | `breadboard1 --audio uda1334` | Breadboard 1 with a [UDA1334A stereo DAC](../hardware/audio.md#uda1334a-stereo-dac) on the same I2S pins |
| `prg32_breadboard2_esp32c6devkit_ili9341_max98357a` | `breadboard2` | [Breadboard 2](../hardware/profiles/breadboard2.md): analog thumbstick (ADC1 on GPIO0, GPIO1), A (18), B (19), C (11), D (3), L (21), R (22), MAX98357A |
| `prg32_breadboard2_esp32c6devkit_ili9341_uda1334a` | `breadboard2 --audio uda1334` | Breadboard 2 with a UDA1334A |
| `prg32_pcb1_esp32c6devkit_ili9341_max98357a` | `pcb1` | [PCB 1](../hardware/profiles/pcb1.md): the earlier breadboard pins (LCD D/C on GPIO8), DOWN on GPIO13 (native USB D+), no L/R, MAX98357A, the GPIO8 RGB LED for the boot indication only |
| `prg32_pcb1_esp32c6devkit_ili9341_uda1334a` | `pcb1 --audio uda1334` | PCB 1 with a UDA1334A |
| `prg32_pad_esp32c6devkit_ili9341_max98357a` | `prg32-pad` | [PRG32-pad](../hardware/profiles/prg32-pad.md) (work in progress): the `breadboard2` pins, two MAX98357A in stereo, RGB LED on GPIO8, microSD CS (GPIO16) reserved |
| `prg32_pad_esp32c6devkit_ili9341_uda1334a` | `prg32-pad --audio uda1334` | PRG32-pad with a UDA1334A |
| `may_maypad32_esp32c6devkit_ili9341_max98357a` | (new) | [MAYpad32](../hardware/profiles/maypad32.md) by MAY: the `breadboard2` pins as stated on 2026-12-17, not checked on a MAYpad32 |
| `waveshare_none_esp32p4devkit_ili9341_es8311` | `p4devkit1_ili9341`, `p4devkit1` | [Waveshare ESP32-P4-Module DEV-KIT, ILI9341](../hardware/profiles/p4devkit1_ili9341.md): ILI9341 at 27 MHz, analog joystick whose click reads as A, A to D, no START, onboard ES8311; the default of `esp32p4 build` ([ESP32-P4](esp32p4.md)) |
| `waveshare_none_esp32p4devkit_ili9341_uda1334a` | `p4devkit1_ili9341 --audio uda1334` | The same DEV-KIT with a UDA1334A on the header's I2S pins instead of the ES8311 |
| `waveshare_none_esp32p4devkit_lt8912b_es8311` | `p4devkit1_lt8912b` | [DEV-KIT desktop mode](../hardware/profiles/p4devkit1_lt8912b.md): HDMI through an LT8912B at 1280x720, USB keyboard or controller, onboard ES8311; contributed, not covered by the [ESP32-P4 support status](esp32p4.md#support-status) |
| `waveshare_none_esp32p4devkit_lt8912b_uda1334a` | `p4devkit1_lt8912b --audio uda1334` | The desktop mode with a UDA1334A |
| `olimex_none_esp32p4pc_lt8912b_es8311` | `p4pc_olimex_hdmi` | [Olimex ESP32-P4-PC](../hardware/profiles/p4pc_olimex_hdmi.md): onboard LT8912B HDMI at 1280x720, ES8311 on the headphone jack, device protocol on USB-C (USB Serial/JTAG), no Wi-Fi; no I2S header pins, so no UDA1334A |

`qemu` is the name QEMU desktop builds report; they take no pin profile and
configure the virtual RGB panel and UART input through
`profiles/sdkconfig.defaults.qemu`.

The former names still work wherever a profile is given (`-p`, the
`sdkconfig` of an existing build directory, the release flasher), and
`--audio uda1334` still works: it builds the profile's `_uda1334a` ID, so
`-p pcb1 --audio uda1334` and `-p prg32_pcb1_esp32c6devkit_ili9341_uda1334a`
are the same firmware. A profile without such a variant refuses it. Only a
profile of your own whose name is not an ID gets the device as the
`profiles/sdkconfig.audio.uda1334` fragment. The hardware documents keep
their former names: one document describes the wiring of every ID of that
hardware.

### Selecting a Pin Profile

There are two primary ways to select a pin configuration:

#### 1. Via `idf.py menuconfig` (Interactive Dropdown)
You can set a persistent pin configuration default in your `sdkconfig` via `menuconfig`:
1. Run `idf.py menuconfig`.
2. Navigate to `Component config` -> `PRG32 Framework` -> `PRG32 Board Configuration` -> `Hardware Pin Profile`.
3. Choose your pin profile from the dropdown:
   - **`None (no default - build halts)`**: The default setting. Pin configuration is omitted; any physical build will halt at build time if unconfigured.
   - **One entry per profile ID**, such as `prg32_breadboard1_esp32c6devkit_ili9341_max98357a (First breadboard, digital joystick, MAX98357A; formerly breadboard1)`. The pin numbers are in `profiles/sdkconfig.pins.<id>` and are merged into the build, overriding the `-1` menuconfig defaults. The ESP32-P4 IDs are shown only for the ESP32-P4 target.
   - **`Custom Profile (configure pins manually in menuconfig)`**: If and only if Custom profile is activated, the build uses the pin values set manually in `menuconfig` and saved in `sdkconfig`. No external profile file is appended.

#### 2. Via PRG32 Tooling (`--pin-profile`)
Pass the `--pin-profile` (or `--pins`, or `-p`) flag when building. If no pin profile is supplied and no Custom Profile is configured in `sdkconfig`, the build command fails fast with a helpful error.

```bash
# List the profile IDs, their chip, and their former names
python3 -m prg32 esp32c6 pins

# Build with breadboard 1 pins
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_max98357a

# Build with breadboard 2 pins (analog joystick)
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard2_esp32c6devkit_ili9341_max98357a

# The former name builds the same firmware
python3 -m prg32 esp32c6 build --pin-profile breadboard2

# Build and flash directly
python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard2_esp32c6devkit_ili9341_max98357a && python3 -m prg32 esp32c6 flash
```

For direct `idf.py` builds, add the profile to `SDKCONFIG_DEFAULTS`:

```bash
idf.py -B build-esp32c6 \
  -D SDKCONFIG_DEFAULTS="profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6;profiles/sdkconfig.pins.prg32_breadboard2_esp32c6devkit_ili9341_max98357a" \
  build
```

An existing build directory whose `sdkconfig` was written before the IDs
(2026-12-17) still names a former profile; `python3 -m prg32 esp32c6
build` without `-p`, and a direct `idf.py build`, map it to its ID. Change
profiles with a full build (without `-s -k`), so that the new ID is the one
the firmware reports.

### Adding a New Pin Profile

A new pin layout (such as a custom PCB or alternative display harness) needs
no Python code:

1. Create `profiles/sdkconfig.pins.<name>` (e.g. `profiles/sdkconfig.pins.myboard`).
2. Set `CONFIG_PRG32_PINS_CONFIGURED=y` and define the relevant pins:
   ```ini
   CONFIG_PRG32_PINS_CONFIGURED=y
   # The name the firmware reports in HELLO
   CONFIG_PRG32_DEFAULT_PIN_PROFILE="myboard"
   CONFIG_PRG32_PIN_LCD_MOSI=7
   CONFIG_PRG32_PIN_LCD_MISO=2
   CONFIG_PRG32_PIN_LCD_SCLK=6
   CONFIG_PRG32_PIN_LCD_CS=10
   CONFIG_PRG32_PIN_LCD_DC=8
   CONFIG_PRG32_PIN_LCD_RST=9
   CONFIG_PRG32_PIN_LCD_BL=5
   CONFIG_PRG32_PIN_BTN_UP=3
   CONFIG_PRG32_PIN_BTN_DOWN=0
   CONFIG_PRG32_PIN_BTN_LEFT=18
   CONFIG_PRG32_PIN_BTN_RIGHT=19
   CONFIG_PRG32_PIN_BTN_START=20
   CONFIG_PRG32_PIN_BTN_A=21
   CONFIG_PRG32_PIN_BTN_B=22
   CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO=4
   CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO=11
   CONFIG_PRG32_AUDIO_I2S_DATA_GPIO=23
   CONFIG_PRG32_AUDIO_I2S_SD_GPIO=-1
   CONFIG_PRG32_PIN_BUZZER=-1
   CONFIG_PRG32_PIN_RGB_LED=-1
   ```
3. Build with your profile immediately:
   ```bash
   python3 -m prg32 esp32c6 build --pin-profile myboard
   ```

> [!NOTE]
> A profile of your own needs **no change to `Kconfig` or C code**: it is
> recognized by `python3 -m prg32 esp32c6 pins` and built with
> `--pin-profile <name>`, and its firmware reports the
> `CONFIG_PRG32_DEFAULT_PIN_PROFILE` it sets. A profile added to the
> repository gets an ID and its own Kconfig entry instead
> ([adding a profile](../hardware/profiles/README.md#adding-a-profile)).
