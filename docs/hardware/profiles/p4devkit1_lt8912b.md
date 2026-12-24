# PRG32 Hardware Pin Profile: P4 DEV-KIT 1, LT8912B HDMI (desktop mode)

> **Profile IDs** ([profile IDs](../../usage/profiles.md#profile-ids)),
> formerly `p4devkit1_lt8912b`:
> - `waveshare_none_esp32p4devkit_lt8912b_es8311`: the onboard ES8311 codec
> - `waveshare_none_esp32p4devkit_lt8912b_uda1334a`: the same hardware with a
>   [UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac) on the I2S pins
>   (former build: `-p p4devkit1_lt8912b --audio uda1334`)
>
> `python3 -m prg32 esp32p4 build -p p4devkit1_lt8912b` still builds `waveshare_none_esp32p4devkit_lt8912b_es8311`.

This document specifies the pinout and wiring for the **`p4devkit1_lt8912b`**
hardware profile (`profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_lt8912b_es8311`): a Waveshare
ESP32-P4-Module DEV-KIT that drives an HDMI monitor through an LT8912B
MIPI-DSI to DVI bridge, takes its input from a USB keyboard or game
controller, and plays sound through the board's ES8311 codec. It has no
ILI9341 panel, no joystick, and no GPIO buttons.

> [!IMPORTANT]
> This profile was contributed in
> [pull request 63](https://github.com/riscv-prg32/PRG32/pull/63). It builds
> in CI. On 2026-12-16 a person saw its HDMI picture on a 16:9 TV, stable but
> stretched to 16:9 by the TV in the 800x600 mode, and in proportion with the
> [1280x720 mode](../lt8912b_hdmi.md#output-modes), which the profile has
> selected since
> ([record](../../../evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt)); the
> HDMI output is still **not covered** by the
> [ESP32-P4 support status](../../usage/esp32p4.md#support-status). It builds
> only for the ESP32-P4 (`python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_lt8912b_es8311`); the
> ESP32-C6 build refuses it.

*No figure yet: no drawing of this wiring exists.*

**Source of the pins.** The bridge pins are the contributor's wiring in pull
request 63; the codec, amplifier, and Ethernet pins are the DEV-KIT's
onboard wiring, the same as in [`p4devkit1_ili9341`](p4devkit1_ili9341.md). None of them was
read from the manufacturer schematic for this profile.

> [!WARNING]
> - **GPIO7 and GPIO8** carry I2C for both the LT8912B and the ES8311 codec.
>   Do not wire other I2C devices with addresses 0x18 or 0x48 to 0x4A to them.
> - **GPIO37 and GPIO38** are UART0 TX and RX, which carry the console, the
>   [device protocol](../../software/usb_protocol.md), and esptool through the
>   board's USB-UART bridge. Do not wire anything else to them.
> - **GPIO53** switches the onboard speaker amplifier of the ES8311 path.

## Overview

- **Architecture Target**: ESP32-P4 (Waveshare ESP32-P4-Module DEV-KIT)
- **Board**: Waveshare ESP32-P4-Module DEV-KIT; USB-UART bridge WCH CH343 on UART0
- **Display**: HDMI monitor through an LT8912B MIPI-DSI to DVI bridge on the board's 2-lane MIPI-DSI connector, 1200 Mbit/s per lane; 1280x720 60 Hz (16:9), console image tripled to 960x720 between black bars ([LT8912B guide](../lt8912b_hdmi.md#output-modes))
- **Input Type**: None wired (`CONFIG_PRG32_JOYSTICK_NONE=y`); a USB keyboard, mouse, or game controller on the USB-A port, or the KEY message
- **Action Buttons**: None wired; START is not required (`CONFIG_PRG32_START_BUTTON_REQUIRED=n`)
- **Bumper Buttons**: None (`CONFIG_PRG32_ENABLE_LR_BUTTONS=n`)
- **Audio**: Onboard ES8311 codec and speaker amplifier (default); external MAX98357A on the header as an option; an external UDA1334A stereo DAC on the same I2S pins is the profile `waveshare_none_esp32p4devkit_lt8912b_uda1334a`
- **RGB LED**: None (`CONFIG_PRG32_PIN_RGB_LED=-1`, `CONFIG_PRG32_PIN_SHARED_RGB_LED=-1`)
- **Storage**: onboard microSD socket (`CONFIG_PRG32_SD_CARD=y`, [microSD card](../sd_card.md))
- **Memory**: PSRAM on (from `profiles/sdkconfig.defaults.esp32p4`); it holds the 1.44 MB frame
- **Configuration Profile**: `profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_lt8912b_es8311`, with `profiles/sdkconfig.defaults.esp32p4`

## Pinout and Wiring

### Display: LT8912B MIPI-DSI to DVI bridge

| ESP32-P4 signal | LT8912B signal | Description |
|---|---|---|
| MIPI-DSI connector, clock lane | DSI CLK | DSI clock, from the board's DSI flat cable connector |
| MIPI-DSI connector, data lanes 0 and 1 | DSI D0, D1 | Two lanes at 600 Mbit/s each |
| GPIO7 | I2C SDA | Bridge registers (0x48, 0x49, 0x4A), 100 kHz; shared with the ES8311 |
| GPIO8 | I2C SCL | Shared with the ES8311 |
| Not wired (-1) | RESET | Not driven by a GPIO |
| — | HDMI connector | To the monitor |

| ILI9341 signal | Setting |
|---|---|
| SCLK, MOSI, MISO, CS, DC, RST | Not wired (-1) |
| Backlight | Not wired (`CONFIG_PRG32_PIN_LCD_BL=-1`) |

### Controls

| ESP32-P4 GPIO | Input Signal | Description |
|---|---|---|
| Not wired (-1) | Joystick X, Y, click | No joystick (`CONFIG_PRG32_JOYSTICK_NONE=y`) |
| Not wired (-1) | A, B, C, D | No buttons: use a USB keyboard or controller |
| Not wired (-1) | START / SELECT | No button: use a USB keyboard or controller, or `python3 -m prg32 esp32p4 key START --port PORT` |
| Not wired (-1) | L, R | No bumpers |
| Not wired (-1) | SETUP | No setup button (`CONFIG_PRG32_PIN_SETUP=-1`) |
| USB-A port 1 (USB-OTG host) | USB HID | [Keyboards and mice](../usb_keyboard_mouse.md), [game controllers](../usb_gamepad.md) |

### Audio: Onboard ES8311 Codec (default)

| ESP32-P4 GPIO | ES8311 Signal | Description |
|---|---|---|
| GPIO7 | I2C SDA | Codec control (address 0x18); shared with the LT8912B |
| GPIO8 | I2C SCL | Codec control |
| GPIO13 | MCLK | Master clock |
| GPIO12 | BCLK / SCLK | I2S bit clock |
| GPIO10 | WS / LRCK | I2S word select |
| GPIO9 | DSDIN | I2S data to the codec |
| GPIO53 | PA enable | Speaker amplifier enable (high = on) |

### Audio: External MAX98357A (option)

Choosing **PRG32 Audio > Audio output device > MAX98357A**
(`CONFIG_PRG32_AUDIO_MAX98357A`) sends I2S to the header instead.

| ESP32-P4 GPIO | MAX98357A Pin | Description |
|---|---|---|
| GPIO20 | BCLK | I2S bit clock |
| GPIO27 | LRC / WS | I2S word select |
| GPIO32 | DIN | I2S data (shared with the I3C connector) |
| Not wired (-1) | SD / MODE | Strap for the channel; not driven by a GPIO |

### Audio: External UDA1334A Stereo DAC (option)

The profile `waveshare_none_esp32p4devkit_lt8912b_uda1334a` (former build: `--audio uda1334`)
sets `CONFIG_PRG32_AUDIO_UDA1334=y` and `CONFIG_PRG32_AUDIO_MODE_STEREO=y`, which
sends stereo I2S on this profile's I2S pins to a UDA1334A breakout such as the
Adafruit I2S Stereo Decoder, instead of the onboard ES8311 codec. No MCLK is sent and no codec is set
up: the DAC's PLL follows WS, from 16 to 50 kHz, which covers this build's
rate ([UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac)).

```bash
python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_lt8912b_uda1334a
```

| ESP32-P4 GPIO | UDA1334A Pin | Description |
|---|---|---|
| 3V3 or 5V (header) | VIN | Supply; the breakout's regulator makes its 3.3 V |
| GND | GND | Common ground |
| GPIO20 | BCLK | I2S bit clock |
| GPIO27 | WSEL | I2S word select |
| GPIO32 | DIN | I2S data |
| Not wired (`CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO=-1`) | MUTE | Tie to GND; or wire a GPIO and set it in the fragment or `profiles/sdkconfig.defaults.local` (high mutes) |
| Not wired | SCLK, PLL, SF0, SF1, DEEM | Leave at the breakout's defaults: audio mode (clock from WS), I2S format, no de-emphasis |
| — | Left / right outputs, 3.5 mm jack | Line level: to an amplifier, powered speakers, or headphones; never to a passive speaker |

These are the header pins of the MAX98357A option; GPIO32 is shared with the I3C connector,
so leave that connector empty. Wire by the header's printed labels. Steps, a sound test, and
what to check when it is silent: [wiring the breakout](../audio.md#wiring-the-breakout).


### Ethernet (onboard)

| ESP32-P4 GPIO | Signal |
|---|---|
| GPIO31 | MDC |
| GPIO52 | MDIO |
| GPIO51 | PHY reset |
| GPIO28, 29, 30 | RMII RXDV, RXD0, RXD1 |
| GPIO34, 35 | RMII TXD0, TXD1 |
| GPIO49, 50 | RMII TXEN, REF_CLK (input) |

PHY address 1 (`CONFIG_PRG32_ETHERNET_PHY_ADDR=1`); see
[Ethernet](../../usage/network.md#ethernet).

### microSD Card

The DEV-KIT's onboard microSD socket, on SDMMC slot 0 with a 4-bit bus at
20 MHz (`CONFIG_PRG32_SD_CARD=y`). The socket's I/O is powered by the chip's
on-chip LDO channel 4 (`CONFIG_PRG32_SD_LDO_CHANNEL=4`), not the MIPI D-PHY's
channel 3. Behaviour, folders and limits: [microSD card](../sd_card.md); not yet
tried with a card.

| ESP32-P4 GPIO | Card Signal | Description |
|---|---|---|
| GPIO39 | D0 | Data 0 |
| GPIO40 | D1 | Data 1 |
| GPIO41 | D2 | Data 2 |
| GPIO42 | D3 | Data 3 |
| GPIO43 | CLK | Clock |
| GPIO44 | CMD | Command |
| Not wired (-1) | Power switch | `CONFIG_PRG32_SD_POWER_GPIO=-1` (the board table names GPIO45; left alone) |

### Not Used by This Profile

| Signal | Setting |
|---|---|
| Buzzer | `CONFIG_PRG32_PIN_BUZZER=-1` |
| RGB LED | `CONFIG_PRG32_PIN_RGB_LED=-1`, `CONFIG_PRG32_PIN_SHARED_RGB_LED=-1` |
| Wi-Fi | Through the onboard ESP32-C6 over SDIO, GPIO 14 to 19 and reset GPIO 54 ([ESP32-P4 Wi-Fi](../../usage/esp32p4.md#wi-fi-and-bluetooth-through-the-esp32-c6)) |

### GPIO Usage Summary

| ESP32-P4 GPIO | Function |
|---|---|
| GPIO7 | I2C SDA (LT8912B and ES8311) |
| GPIO8 | I2C SCL (LT8912B and ES8311) |
| GPIO9 | ES8311 I2S data |
| GPIO10 | ES8311 I2S WS |
| GPIO12 | ES8311 I2S BCLK |
| GPIO13 | ES8311 MCLK |
| GPIO20 | MAX98357A or UDA1334A BCLK (option) |
| GPIO27 | MAX98357A or UDA1334A WS (option) |
| GPIO28, 29, 30 | Ethernet RMII RXDV, RXD0, RXD1 |
| GPIO31 | Ethernet MDC |
| GPIO32 | MAX98357A or UDA1334A DIN (option); I3C connector |
| GPIO34, 35 | Ethernet RMII TXD0, TXD1 |
| GPIO37 | UART0 TX (console, device protocol, esptool) |
| GPIO38 | UART0 RX |
| GPIO39, 40, 41, 42 | microSD D0 to D3 (SDMMC slot 0) |
| GPIO43 | microSD CLK |
| GPIO44 | microSD CMD |
| GPIO49, 50 | Ethernet RMII TXEN, REF_CLK (input) |
| GPIO51 | Ethernet PHY reset |
| GPIO52 | Ethernet MDIO |
| GPIO53 | ES8311 speaker amplifier enable |
| MIPI-DSI | LT8912B (clock lane, data lanes 0 and 1) |

## Build and Flash

```bash
python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_lt8912b_es8311
python3 -m prg32 esp32p4 flash --port PORT
```

## History

- 2026-12-13: profile added from pull request 63 (LT8912B HDMI output, no
  joystick) as `p4devkit2`, renamed `p4devkit1_lt8912b` before merging (the
  same DEV-KIT as `p4devkit1_ili9341`); built in CI and locally, not run on a
  board in this repository's evidence.
- 2026-12-13: microSD card on (`CONFIG_PRG32_SD_*`, the same settings as
  `p4devkit1_ili9341`), so every ESP32-P4 profile builds it.
- 2026-12-16: first board run (Adafruit LT8912B breakout, a 16:9 TV): the
  TV stretched the 800x600 picture to 16:9; HDMI at 1280x720
  (`CONFIG_PRG32_LT8912B_MODE_1280X720`) keeps it in proportion, as on the
  Olimex ESP32-P4-PC
  ([record](../../../evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt)).
