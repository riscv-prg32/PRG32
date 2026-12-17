# PRG32 Hardware Pin Profile: MAYpad32

This document specifies the pinout of the **MAYpad32** hardware profile
`may_maypad32_esp32c6devkit_ili9341_max98357a`
(`profiles/sdkconfig.pins.may_maypad32_esp32c6devkit_ili9341_max98357a`): the
[MAYpad32](https://madaboutyou.it/maypad32/) joypad by MAY (Mad About You),
an ESP32-C6 board with a 2.8-inch ILI9341 SPI display and MAX98357A I2S audio.

> **Profile ID** ([profile IDs](../../usage/profiles.md#profile-ids)):
> `may_maypad32_esp32c6devkit_ili9341_max98357a`, added on 2026-12-17. It has no
> former name and no UDA1334A variant.

> [!WARNING]
> - **Pins not checked on a MAYpad32.** On 2026-12-17 the user stated that the
>   MAYpad32 is wired like the `breadboard2` profile, so this profile uses
>   exactly the `breadboard2` pins. Nobody has checked them against a MAYpad32
>   or its schematic, and the MAY page describes a digital joystick, while
>   these pins read an analog one on GPIO0 and GPIO1. Check the board before
>   relying on the tables below, and correct both this page and the profile
>   file in the same change if they differ.
> - GPIO9 is an ESP32-C6 strapping pin and the DevKitC-1 **BOOT** button; this
>   profile puts the display CS on it.
> - GPIO12/GPIO13 are the native USB D-/D+ pair used for uploads and the
>   device protocol. Never wire anything to them.

There is no figure of the MAYpad32 yet: a figure is added once its wiring is
checked on a board.

## Overview

- **Architecture Target**: ESP32-C6 (ESP32-C6-DevKitC-1 pinout, the `esp32c6devkit` board field)
- **Display**: ILI9341 2.8" SPI TFT (320x240) with CS on GPIO9, DC on GPIO10, and RST wired to the ESP32-C6 EN (`RST`) pin
- **Input Type**: 2-Axis Analog Thumbstick (potentiometers read via ADC1 one-shot mode), as stated, not checked
- **Action Buttons**: A (GPIO18), B (GPIO19), C (GPIO11), D (GPIO3), and START/SELECT (GPIO20)
- **Bumper Buttons**: L on GPIO21 and R on GPIO22, turned on by the profile (`CONFIG_PRG32_ENABLE_LR_BUTTONS=y`)
- **Audio**: MAX98357A I2S DAC / amplifier with LRC/WS on GPIO15
- **RGB LED**: Off (`CONFIG_PRG32_PIN_RGB_LED=-1`)
- **Configuration Profile**: `profiles/sdkconfig.pins.may_maypad32_esp32c6devkit_ili9341_max98357a`

## Pinout and Wiring

### Display (ILI9341 SPI TFT)

| ESP32-C6 GPIO | ILI9341 Signal | Description | Notes |
|---|---|---|---|
| 3V3 | VCC | 3.3V Logic Supply | |
| GND | GND | Ground | |
| GPIO7 | MOSI | SPI Master Out Slave In | Fast SPI (SPI2 IOMUX) |
| GPIO2 | MISO / DO | SPI Master In Slave Out | Fast SPI (SPI2 IOMUX); used to read the display ID at boot |
| GPIO6 | SCLK | SPI Serial Clock | Fast SPI (SPI2 IOMUX) |
| GPIO9 | CS | Display Chip Select | Active-low; GPIO9 is the strapping/BOOT pin, see the warning below |
| GPIO10 | DC | Data / Command Select | |
| EN (`RST` header pin) | RST | Hardware Reset | No GPIO (`CONFIG_PRG32_PIN_LCD_RST=-1`); reset together with the ESP32-C6, see [Display Reset Line](#display-reset-line) |
| GPIO5 | BL / LED | Backlight control | Active-high |

#### Display Reset Line

The ILI9341 RST pin is wired to the ESP32-C6-DevKitC-1 header pin labelled
`RST`, which is the chip enable (EN) input. No GPIO drives the display reset.

- **Hardware reset with the chip.** EN goes low at power-up, when the board's
  RST button is pressed, and when the USB-UART bridge auto-resets the board
  for flashing. While EN is low, the ESP32-C6 is off and the display is held
  in reset; when EN rises, both start together. The ILI9341 needs about 120 ms
  after a reset before it accepts setup commands, and the ESP32-C6 boot alone
  takes longer, so the timing is met. The display reset input tolerates the
  slow EN edge produced by the board's pull-up and capacitor.
- **Software restarts.** `esp_restart()`, panics, and watchdog resets happen
  inside the chip and do not drive EN, so the display gets no hardware reset.
  Every boot runs the display initialization, which raises CS and sends the
  ILI9341 software reset command before configuring the controller, so the
  screen is reset on these restarts too (see the [ILI9341 notes](../ili9341.md#reset-line)).
- **Electrical load.** The display RST input only senses voltage and draws
  almost no current, so it does not hold EN low and the ESP32-C6 boots
  normally. A pull-up resistor on the display module pulls the same way as the
  board's EN pull-up and is harmless.

> [!WARNING]
> Never wire a GPIO to EN, and never connect the display RST to both EN and a
> GPIO. When a GPIO pulls EN low the ESP32-C6 switches itself off and the GPIO
> stops driving, and it fights the RST button and the auto-reset circuit.

### Controls: 2-Axis Analog Joystick, Buttons & Bumpers

The analog joystick connects two potentiometers (X and Y axes) between 3.3V and GND, providing analog voltages to the ESP32-C6 SAR ADC1. Directional detection supports simultaneous multi-axis activation (diagonals).

| ESP32-C6 GPIO | ADC Channel | Input Signal | Description |
|---|---|---|---|
| GPIO0 | ADC1_CH0 | P1 X AXIS | Horizontal axis (0 to 3.3V). Left < 1300 (`LEFT_THRESHOLD`), Right > 2800 (`RIGHT_THRESHOLD`) |
| GPIO1 | ADC1_CH1 | P1 Y AXIS | Vertical axis (0 to 3.3V). Up < 1300 (`UP_THRESHOLD`), Down > 2800 (`DOWN_THRESHOLD`) |
| GPIO20 | - | P1 START / SELECT | Joystick thumbstick switch or button to GND |
| GPIO18 | - | P1 A | Action button A, momentary switch to GND |
| GPIO19 | - | P1 B | Action button B, momentary switch to GND |
| GPIO11 | - | P1 C | Action button C, momentary switch to GND |
| GPIO3 | - | P1 D | Action button D, momentary switch to GND |
| GPIO21 | - | P1 L | Left bumper, momentary switch to GND |
| GPIO22 | - | P1 R | Right bumper, momentary switch to GND |

> [!WARNING]
> GPIO9 is an ESP32-C6 strapping pin: if it is low at reset, the chip starts
> the ROM download mode instead of PRG32. It is also wired to the DevKitC-1
> **BOOT** button. This profile therefore puts the display CS on GPIO9, a
> signal nobody presses: the display input never pulls the pin low, and the
> boot pull-up keeps the display deselected until the driver starts. Pressing
> BOOT while PRG32 runs only holds CS low and may glitch the screen briefly.
> Never wire buttons to GPIO9 or to GPIO12/GPIO13 (the native USB D-/D+ pair
> used for uploads and the device protocol).

> [!NOTE]
> The firmware converts both ADC1 channels each time input is read (`adc_oneshot`, see [sampling backend](../joystick.md#mechanical--electrical-operation-1)). The raw 12-bit samples (0–4095) become calibrated `-127..127` axes, and the directional button bits (`PRG32_BTN_LEFT`, `PRG32_BTN_RIGHT`, `PRG32_BTN_UP`, `PRG32_BTN_DOWN`, diagonals included) are derived from them with `CONFIG_PRG32_JOYSTICK_DIRECTION_THRESHOLD=40` from this profile. See [direction bits](../joystick.md#adc-range-and-direction-bits) and [joystick calibration](../joystick.md#joystick-calibration).

### Audio (I2S MAX98357A)

The audio configuration uses MAX98357A I2S DAC/Amp with LRCLK/WS on GPIO15.

#### Mono Configuration
| ESP32-C6 GPIO | MAX98357A Signal | Description |
|---|---|---|
| 3V3 or 5V | VIN | Power supply |
| GND | GND | Ground |
| GPIO4 | BCLK | I2S Bit Clock |
| GPIO15 | LRC / WS | I2S Word Select / Left-Right Clock |
| GPIO23 | DIN | I2S Serial Data |
| Not wired (`-1`) | SD / MODE | Optional shutdown / mode |

#### Stereo Configuration
| ESP32-C6 GPIO | Left MAX98357A | Right MAX98357A | Description |
|---|---|---|---|
| 3V3 or 5V | VIN | VIN | Power supply |
| GND | GND | GND | Common ground |
| GPIO4 | BCLK | BCLK | Shared I2S Bit Clock |
| GPIO15 | LRC / WS | LRC / WS | Shared I2S Word Select |
| GPIO23 | DIN | DIN | Shared I2S Data |
| Same as VIN (> 1.4V) | SD / MODE | - | Left channel select |
| 0.77V to 1.4V (390 kΩ to VIN) | - | SD / MODE | Right channel select |

### Onboard RGB LED

| ESP32-C6 GPIO | Setting | Description |
|---|---|---|
| GPIO8 | (hardwired on the DevKitC-1) | Onboard WS2812 data input; no other signal uses GPIO8 in this profile |
| Not wired (`-1`) | `CONFIG_PRG32_PIN_RGB_LED` | Set to `8` to enable the LED API and the audio visualizer |
| Not set (`-1`) | `CONFIG_PRG32_PIN_SHARED_RGB_LED` | Not needed: the LED does not share a pin with the display (see [Shared Boot Indication](../rgb_led.md#shared-boot-indication)) |

### GPIO Usage Summary

| ESP32-C6 GPIO | Function |
|---|---|
| GPIO0 | Joystick X (ADC1_CH0) |
| GPIO1 | Joystick Y (ADC1_CH1) |
| GPIO2 | LCD MISO |
| GPIO3 | Button D |
| GPIO4 | I2S BCLK |
| GPIO5 | LCD backlight |
| GPIO6 | LCD SCLK |
| GPIO7 | LCD MOSI |
| GPIO8 | Free (DevKitC-1 WS2812 data) |
| GPIO9 | LCD CS (strapping pin, BOOT button) |
| GPIO10 | LCD DC |
| GPIO11 | Button C |
| GPIO12, GPIO13 | Native USB D-/D+, never wired |
| GPIO15 | I2S LRCLK / WS |
| GPIO18 | Button A |
| GPIO19 | Button B |
| GPIO20 | START / SELECT |
| GPIO21 | Button L |
| GPIO22 | Button R |
| GPIO23 | I2S DIN |
| GPIO14, GPIO16, GPIO17 | Free |

## Power Distribution

Not documented yet: the MAYpad32's power circuit has not been checked. Power it
as its maker describes; the DevKitC-1 rules hold for the module (3.3 V logic,
ADC inputs at most 3.3 V).

## Profile File

`profiles/sdkconfig.pins.may_maypad32_esp32c6devkit_ili9341_max98357a` sets every pin above,
`CONFIG_PRG32_JOYSTICK_ANALOG=y` with
`CONFIG_PRG32_JOYSTICK_DIRECTION_THRESHOLD=40`,
`CONFIG_PRG32_ENABLE_LR_BUTTONS=y`, `CONFIG_PRG32_PIN_SETUP=-1`,
`CONFIG_PRG32_PIN_BUZZER=-1`, and `CONFIG_PRG32_AUDIO_I2S_SD_GPIO=-1`. Audio
mode (mono) and the other options keep their Kconfig defaults.
`tests/test_profile_ids.py` fails if the file stops matching the
`breadboard2` pins, so a correction after a board check changes that test too.

## Software & Build Selection

```bash
# PRG32 CLI
python3 -m prg32 esp32c6 build --pin-profile may_maypad32_esp32c6devkit_ili9341_max98357a

# Direct ESP-IDF build
idf.py -D SDKCONFIG_DEFAULTS="profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32c6;profiles/sdkconfig.pins.may_maypad32_esp32c6devkit_ili9341_max98357a" build
```

In `idf.py menuconfig` choose `Component config` -> `PRG32 Framework` ->
`PRG32 Board Configuration` -> `Hardware Pin Profile` ->
`may_maypad32_esp32c6devkit_ili9341_max98357a (MAYpad32 by MAY, MAX98357A (breadboard2 pins))`.

The release workflow does not publish this profile until it is tried on a
MAYpad32 ([firmware releases](../../usage/firmware_releases.md#profile-names)).

## Related Documentation

- [Profile IDs](../../usage/profiles.md#profile-ids)
- [ILI9341 display](../ili9341.md)
- [Joystick](../joystick.md)
- [Audio](../audio.md)
- [RGB LED](../rgb_led.md)
