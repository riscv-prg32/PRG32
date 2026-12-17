# PRG32 Hardware Pin Profile: PRG32-pad

> **Profile IDs** ([profile IDs](../../usage/profiles.md#profile-ids)),
> formerly `prg32-pad`:
> - `prg32_pad_esp32c6devkit_ili9341_max98357a`: MAX98357A I2S audio
> - `prg32_pad_esp32c6devkit_ili9341_uda1334a`: the same hardware with a
>   [UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac) on the I2S pins
>   (former build: `-p prg32-pad --audio uda1334`)
>
> `python3 -m prg32 esp32c6 build -p prg32-pad` still builds `prg32_pad_esp32c6devkit_ili9341_max98357a`.

This document specifies the pinout, schematic, and power distribution for the
**`prg32-pad`** hardware profile (`profiles/sdkconfig.pins.prg32_pad_esp32c6devkit_ili9341_max98357a`).
`prg32-pad` describes the PRG32-pad handheld PCB: an open-hardware
(CERN-OHL-P-2.0) carrier with a bare ESP32-C6-WROOM-1 module, a 3.2-inch
ILI9341 display, an analog thumbstick, buttons A, B, C, D, L, R, two native
MAX98357A amplifiers, a rear RGB LED, and USB-C with Li-ion charging. It keeps
the `breadboard2` GPIO assignment, so the same firmware logic runs on both.

The board design lives in the
[riscv-prg32/PRG32-pad](https://github.com/riscv-prg32/PRG32-pad) repository
(KiCad 10 sources, generators, manufacturing package). It is a **release
candidate**: routed, ERC/DRC clean, but awaiting engineering review before
the first fabrication run.

![PRG32-pad landscape board, front side (KiCad 3D render, Rev B)](../images/prg32-pad-landscape-top.png)

*Figure: KiCad 10 3D render of the PRG32-pad Rev B landscape board, generated
by `tools/generate_assembly_drafts.py` in PRG32-pad. Display and joystick
bodies are simplified stand-in models.*

> [!WARNING]
> - GPIO12/GPIO13 are the native USB D-/D+ pair, wired to the USB-C
>   connector. Never reassign them.
> - GPIO9 (display CS) and GPIO8 (RGB LED, 10 kΩ pull-up) are strapping
>   pins. The board's BOOT button pulls GPIO9 low; hold it while pressing
>   RESET to enter the ROM download mode.
> - GPIO0 and GPIO1 are ADC inputs fed from the 3.3 V rail: 3.3 V only.
> - GPIO16 is wired to the microSD chip select (with a 10 kΩ pull-up). It is
>   also UART0 TX, so PRG32 uses the native USB console.
> - The speaker outputs are bridge-tied (BTL): never connect a speaker lead
>   to GND.

## Overview

- **Architecture Target**: ESP32-C6
- **Board**: PRG32-pad PCB (landscape 210 × 75 mm or portrait 105 × 160 mm; same circuit) with an ESP32-C6-WROOM-1-N8 module
- **Display**: ILI9341 3.2" SPI TFT (320x240), no touch (LCDwiki MSP3217), CS on GPIO9, DC on GPIO10, RST on the ESP32-C6 EN net; microSD socket on the module, CS on GPIO16 (firmware support planned)
- **Input Type**: 2-axis analog thumbstick (ADC1 one-shot on GPIO0/GPIO1) with push switch as START
- **Action Buttons**: A, B, C, D (GPIO18, GPIO19, GPIO11, GPIO3)
- **Bumper Buttons**: L (GPIO21) and R (GPIO22), `CONFIG_PRG32_ENABLE_LR_BUTTONS=y`
- **Audio**: two MAX98357A (TQFN) on one I2S bus, stereo, LRCLK on GPIO15; an external UDA1334A stereo DAC on the same I2S pins is the profile `prg32_pad_esp32c6devkit_ili9341_uda1334a`
- **RGB LED**: WS2812B on GPIO8 (rear side), `CONFIG_PRG32_PIN_RGB_LED=8`
- **Power**: USB-C, BQ24074 Li-ion charger with power path, 5 V boost, 3.3 V LDO, POWER slide switch
- **Configuration Profile**: `profiles/sdkconfig.pins.prg32_pad_esp32c6devkit_ili9341_max98357a`

## Board Layout

| Side | Components |
|---|---|
| Front | 3.2-inch display (centre/top), analog thumbstick, A/B/C/D diamond, L/R right-angle shoulder switches, PRG32 logo |
| Rear | ESP32-C6-WROOM-1 (antenna overhanging the board edge), USB-C, POWER switch, battery JST-PH connector, charger/boost/LDO, two MAX98357A, speaker JST-PH connectors, RGB LED (centred behind the display), RESET and BOOT buttons, test points |

Landscape: L/R on the top edge, thumbstick left, buttons right. Portrait
(Game Boy-inspired): display at the top, L/R on the side edges beside the
display, thumbstick lower-left, buttons lower-right.

![PRG32-pad portrait board, front side (KiCad 3D render, Rev B)](../images/prg32-pad-portrait-top.png)

### Schematic

The schematic is generated in KiCad 10 from the PRG32-pad design source
(Rev B, four A3 sheets):

- [MCU: ESP32-C6-WROOM-1, reset/boot, strapping](../images/prg32-pad-schematic-mcu.svg)
- [Display, microSD, joystick, buttons, RGB LED](../images/prg32-pad-schematic-display-io.svg)
- [Audio: two MAX98357A](../images/prg32-pad-schematic-audio.svg)
- [Power: USB-C, charger, boost, LDO](../images/prg32-pad-schematic-power.svg)

## Pinout and Wiring

### Display (ILI9341 3.2" SPI TFT, MSP3217)

| ESP32-C6 GPIO | Display pin | Description | Notes |
|---|---|---|---|
| 3V3 | 1 VCC | 3.3 V supply | Module jumper J1 shorted (its LDO bypassed) |
| GND | 2 GND | Ground | |
| GPIO9 | 3 CS | Display chip select | Strapping pin, never pulled low by the display |
| EN | 4 RESET | Hardware reset | `CONFIG_PRG32_PIN_LCD_RST=-1`; reset with the chip |
| GPIO10 | 5 DC/RS | Data / command | |
| GPIO7 | 6 SDI (MOSI) | SPI data out | Shared with microSD |
| GPIO6 | 7 SCK | SPI clock | Shared with microSD |
| GPIO5 | 8 LED | Backlight | Active high |
| GPIO2 | 9 SDO (MISO) | SPI data in | Shared with microSD |
| Not wired | 10–14 | Touch controller | No-touch module |

### microSD (module SD header)

| ESP32-C6 GPIO | SD pin | Notes |
|---|---|---|
| GPIO16 | SD_CS | 10 kΩ pull-up; not in the profile file yet (no Kconfig option); keep GPIO16 unused |
| GPIO7 | SD_MOSI | Shared |
| GPIO2 | SD_MISO | Shared |
| GPIO6 | SD_SCK | Shared |

### Controls

| ESP32-C6 GPIO | ADC Channel | Input Signal | Description |
|---|---|---|---|
| GPIO0 | ADC1_CH0 | P1 X AXIS | Thumbstick X (0 to 3.3 V) |
| GPIO1 | ADC1_CH1 | P1 Y AXIS | Thumbstick Y (0 to 3.3 V) |
| GPIO20 | - | P1 START / SELECT | Thumbstick push switch to GND |
| GPIO18 | - | P1 A | Button to GND |
| GPIO19 | - | P1 B | Button to GND |
| GPIO11 | - | P1 C | Button to GND |
| GPIO3 | - | P1 D | Button to GND |
| GPIO21 | - | P1 L | Left shoulder switch to GND |
| GPIO22 | - | P1 R | Right shoulder switch to GND |

### Audio (I2S MAX98357A)

#### Mono Configuration

The board always fits both amplifiers. A mono build plays the same signal on
the left amplifier only; the right amplifier is silent.

| ESP32-C6 GPIO | MAX98357A (U4, left) | Description |
|---|---|---|
| 5V (boost) | VDD | Supply |
| GND | GND | Ground |
| GPIO4 | BCLK | I2S bit clock |
| GPIO15 | LRCLK | I2S word select |
| GPIO23 | DIN | I2S data |
| Not wired (`-1`) | SD_MODE | Tied to 3.3 V (left channel) |

#### Stereo Configuration (profile default)

| ESP32-C6 GPIO | Left MAX98357A (U4) | Right MAX98357A (U5) | Description |
|---|---|---|---|
| 5V (boost) | VDD | VDD | Supply |
| GND | GND | GND | Ground |
| GPIO4 | BCLK | BCLK | Shared I2S bit clock |
| GPIO15 | LRCLK | LRCLK | Shared word select |
| GPIO23 | DIN | DIN | Shared data |
| Not wired (`-1`) | SD_MODE to 3.3 V | SD_MODE via 210 kΩ to 3.3 V | Left / right channel select |

GAIN_SLOT is grounded (12 dB). Speakers (4 Ω, 3 W) plug into JST-PH
connectors: pin 1 SPK+, pin 2 SPK-.

### Audio: External UDA1334A Stereo DAC (option)

The profile `prg32_pad_esp32c6devkit_ili9341_uda1334a` (former build: `--audio uda1334`)
sets `CONFIG_PRG32_AUDIO_UDA1334=y` and `CONFIG_PRG32_AUDIO_MODE_STEREO=y`, which
sends stereo I2S on this profile's I2S pins to a UDA1334A breakout such as the
Adafruit I2S Stereo Decoder, instead of the MAX98357A amplifiers. No MCLK is sent and no codec is set
up: the DAC's PLL follows WS, from 16 to 50 kHz, which covers this build's
rate ([UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac)).

```bash
python3 -m prg32 esp32c6 build -p prg32_pad_esp32c6devkit_ili9341_uda1334a
```

| ESP32-C6 GPIO | UDA1334A Pin | Description |
|---|---|---|
| 3V3 or 5V | VIN | Supply; the breakout's regulator makes its 3.3 V |
| GND | GND | Common ground |
| GPIO4 | BCLK | I2S bit clock |
| GPIO15 | WSEL | I2S word select |
| GPIO23 | DIN | I2S data |
| Not wired (`CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO=-1`) | MUTE | Tie to GND; or wire a GPIO and set it in the fragment or `profiles/sdkconfig.defaults.local` (high mutes) |
| Not wired | SCLK, PLL, SF0, SF1, DEEM | Leave at the breakout's defaults: audio mode (clock from WS), I2S format, no de-emphasis |
| — | Left / right outputs, 3.5 mm jack | Line level: to an amplifier, powered speakers, or headphones; never to a passive speaker |

The PRG32-pad has no position for a UDA1334A: connect the breakout with wires to the GPIO4, GPIO15, and GPIO23 nets. The soldered MAX98357A stay on those lines and play the same stream.


### RGB LED

| ESP32-C6 GPIO | Setting | Description |
|---|---|---|
| GPIO8 | `CONFIG_PRG32_PIN_RGB_LED=8` | WS2812B data in, rear side, board centre; 10 kΩ pull-up for boot strapping |
| Not set (`-1`) | `CONFIG_PRG32_PIN_SHARED_RGB_LED` | Not shared with the display |

### GPIO Usage Summary

| GPIO | Function |
|---:|---|
| 0 | Thumbstick X (ADC1_CH0) |
| 1 | Thumbstick Y (ADC1_CH1) |
| 2 | SPI MISO (display + microSD) |
| 3 | Button D |
| 4 | I2S BCLK |
| 5 | Display backlight |
| 6 | SPI SCLK (display + microSD) |
| 7 | SPI MOSI (display + microSD) |
| 8 | RGB LED |
| 9 | Display CS (BOOT button) |
| 10 | Display DC |
| 11 | Button C |
| 12 | USB D- |
| 13 | USB D+ |
| 15 | I2S LRCLK |
| 16 | microSD CS (reserved) |
| 17 | Free (UART0 RX, not routed) |
| 18 | Button A |
| 19 | Button B |
| 20 | START (thumbstick switch) |
| 21 | Button L |
| 22 | Button R |
| 23 | I2S DIN |
| EN | Display RESET, RESET button |

## Power Distribution

| Net | Voltage | Source | Loads |
|---|---:|---|---|
| VBUS | 5 V | USB-C (5.1 kΩ CC pull-downs, ESD protected) | Charger input (limit 1.0 A) |
| VBAT | 3.0–4.2 V | Protected 1-cell Li-ion/LiPo on JST-PH (pin 1 +) | Charger (0.5 A charge) |
| VSYS | 4.4 V on USB, VBAT otherwise | BQ24074 power path | Boost and LDO inputs; the POWER switch drives their enable pins (PWR_EN) |
| +5V | 4.95 V | TPS61023 boost | Both MAX98357A, RGB LED (through a diode) |
| +3V3 | 3.3 V | TLV75733P LDO (1 A) | ESP32-C6 module, display, microSD, thumbstick |
| GND | 0 V | | Pours on both layers |

### Pre-power checks

1. With no battery and USB unplugged, confirm no short between VBUS, VSYS,
   +5V, +3V3 and GND (test points TP1–TP6).
2. Check battery polarity at the JST-PH connector before plugging a pack
   (pin 1 must be +).
3. Plug USB with POWER off: the charge LED lights only with a battery fitted.
4. Switch POWER on: +5V ≈ 4.95 V and +3V3 ≈ 3.3 V at the test points.
5. Confirm that the display module's J1 jumper is shorted.

## Profile File

`profiles/sdkconfig.pins.prg32_pad_esp32c6devkit_ili9341_max98357a` sets:

```text
CONFIG_PRG32_PIN_PROFILE_PRG32_PAD=y
CONFIG_PRG32_PINS_CONFIGURED=y
CONFIG_PRG32_PIN_PROFILE_NAME="prg32-pad"

CONFIG_PRG32_PIN_LCD_MOSI=7
CONFIG_PRG32_PIN_LCD_MISO=2
CONFIG_PRG32_PIN_LCD_SCLK=6
CONFIG_PRG32_PIN_LCD_CS=9
CONFIG_PRG32_PIN_LCD_DC=10
CONFIG_PRG32_PIN_LCD_RST=-1
CONFIG_PRG32_PIN_LCD_BL=5

CONFIG_PRG32_JOYSTICK_ANALOG=y
CONFIG_PRG32_PIN_JOYSTICK_X=0
CONFIG_PRG32_PIN_JOYSTICK_Y=1
CONFIG_PRG32_JOYSTICK_DIRECTION_THRESHOLD=40

CONFIG_PRG32_PIN_BTN_START=20
CONFIG_PRG32_PIN_BTN_A=18
CONFIG_PRG32_PIN_BTN_B=19
CONFIG_PRG32_PIN_BTN_C=11
CONFIG_PRG32_PIN_BTN_D=3
CONFIG_PRG32_ENABLE_LR_BUTTONS=y
CONFIG_PRG32_PIN_BTN_L=21
CONFIG_PRG32_PIN_BTN_R=22
CONFIG_PRG32_PIN_SETUP=-1

CONFIG_PRG32_AUDIO_MODE_STEREO=y
CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO=4
CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO=15
CONFIG_PRG32_AUDIO_I2S_DATA_GPIO=23
CONFIG_PRG32_AUDIO_I2S_SD_GPIO=-1

CONFIG_PRG32_PIN_BUZZER=-1
CONFIG_PRG32_PIN_RGB_LED=8
```

Options the file does not set keep their Kconfig defaults, such as
`CONFIG_PRG32_PIN_SHARED_RGB_LED=-1`. There is no microSD option yet; GPIO16
is reserved for it.

## Software & Build Selection

```bash
# PRG32 CLI
python3 -m prg32 esp32c6 build --pin-profile prg32_pad_esp32c6devkit_ili9341_max98357a

# Flash through the USB-C port (native USB Serial/JTAG)
python3 -m prg32 esp32c6 build --pin-profile prg32_pad_esp32c6devkit_ili9341_max98357a && python3 -m prg32 esp32c6 flash

# Direct ESP-IDF build
idf.py -D SDKCONFIG_DEFAULTS="profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6;profiles/sdkconfig.pins.prg32_pad_esp32c6devkit_ili9341_max98357a" build
```

If the USB port stops answering, hold BOOT, press and release RESET, then
release BOOT, and flash again.

In `idf.py menuconfig` choose `Component config` -> `PRG32 Framework` ->
`PRG32 Board Configuration` -> `Hardware Pin Profile` ->
`prg32_pad_esp32c6devkit_ili9341_max98357a (PRG32-pad handheld, two MAX98357A (stereo); formerly prg32-pad)`
or `prg32_pad_esp32c6devkit_ili9341_uda1334a (PRG32-pad handheld, UDA1334A DAC)`.

## History

PRG32-pad started from the `breadboard2` wiring so that breadboard and PCB
units run the same games. Rev B (2026-11) replaced the 2.8-inch display with
the 3.2-inch no-touch module, added the microSD chip select on GPIO16, the
dedicated RGB LED on GPIO8, and the USB-C/battery power stage. Choose
`prg32-pad` for the PCB; a `breadboard2` build also runs on it but leaves the
RGB LED off and plays mono audio.

## Related Documentation

- [Hardware Pin Profiles](README.md): all profiles and how to document one.
- [PRG32-pad repository](https://github.com/riscv-prg32/PRG32-pad): KiCad sources, breadboard prototype guide, release checklist.
- [Joystick & Input](../joystick.md), [ILI9341 Display](../ili9341.md),
  [Audio Hardware](../audio.md), [RGB LED](../rgb_led.md): component behavior.
