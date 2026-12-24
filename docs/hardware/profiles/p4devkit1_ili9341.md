# PRG32 Hardware Pin Profile: P4 DEV-KIT 1, ILI9341

> **Profile IDs** ([profile IDs](../../usage/profiles.md#profile-ids)),
> formerly `p4devkit1_ili9341`:
> - `waveshare_none_esp32p4devkit_ili9341_es8311`: the onboard ES8311 codec
> - `waveshare_none_esp32p4devkit_ili9341_uda1334a`: the same hardware with a
>   [UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac) on the I2S pins
>   (former build: `-p p4devkit1_ili9341 --audio uda1334`)
>
> `python3 -m prg32 esp32p4 build -p p4devkit1_ili9341` still builds `waveshare_none_esp32p4devkit_ili9341_es8311`.

This document specifies the pinout and wiring for the **`p4devkit1_ili9341`**
hardware profile (`profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_ili9341_es8311`; named `p4devkit1`
before 2026-12-13, a name the PRG32 CLI and the release flasher still accept), the supported
ESP32-P4 board ([ESP32-P4](../../usage/esp32p4.md)), first brought up in
[Phase B](../../roadmap/README.md#phase-b-progress): a Waveshare
ESP32-P4-Module DEV-KIT with an ILI9341 display, an analog joystick with a
push switch, four action buttons, the board's ES8311 audio codec, and an
optional external MAX98357A on the 40-pin header.

> [!IMPORTANT]
> The ESP32-P4 is a **supported target**; the features it supports and the
> ones not covered yet are listed in [ESP32-P4](../../usage/esp32p4.md#support-status),
> with their evidence in the
> [traceability matrix](../../../evidence/traceability.md). This profile builds
> only for the ESP32-P4 (`python3 -m prg32 esp32p4 build`); the ESP32-C6 build
> refuses it.

*No figure yet: no schematic or breadboard drawing of this wiring exists.*

**Source of the pins.** The GPIO numbers below are the wiring the user
supplied on 2026-12-03, by the board's 40-pin header labels, not a reading of
the manufacturer schematic. On the board they were checked as far as the
firmware can see: the ES8311 answered on its I2C pins, the joystick ADC and
every button GPIO initialized, the device protocol ran over UART0, and the
ILI9341 accepted its initialization ([evidence](../../../evidence/phase-b-inc1-2026-12-03/checks.txt)).
What the panel shows and what the speaker plays still need a person to
confirm.

> [!WARNING]
> - **GPIO32 and GPIO33** are shared with the board's I3C connector. Leave
>   that connector unused: GPIO33 is the A button and GPIO32 is the
>   MAX98357A data line.
> - **GPIO37 and GPIO38** are UART0 TX and RX, which carry the console, the
>   [device protocol](../../software/usb_protocol.md), and esptool through the
>   board's USB-UART bridge. Do not wire anything else to them.
> - **GPIO21 and GPIO22** are ADC inputs for the joystick: 3.3V only. Never
>   feed the joystick potentiometers from 5V.
> - **GPIO53** switches the onboard speaker amplifier of the ES8311 path.

## Overview

- **Architecture Target**: ESP32-P4 (chip revision v1.3, 16 MB flash, 40 MHz crystal, 360 MHz CPU, two cores, as read from the board)
- **Board**: Waveshare ESP32-P4-Module DEV-KIT; USB-UART bridge WCH CH343 (USB `1a86:55d3`) on UART0
- **Display**: ILI9341 2.8" SPI TFT (320x240), SPI at 27 MHz (26.7 MHz actual) from the system PLL, MISO not wired
- **Input Type**: Analog 2-axis joystick on ADC1 (GPIO21 = channel 5, GPIO22 = channel 6); its push switch (GPIO23) reads as A
- **Action Buttons**: A, B, C, D, normally open to GND with internal pull-ups; no START/SELECT button
- **Bumper Buttons**: None (`CONFIG_PRG32_ENABLE_LR_BUTTONS=n`)
- **Audio**: Onboard ES8311 codec and speaker amplifier (default); external MAX98357A on the header as an option; 48 kHz (16 kHz before Phase D increment 11), 16-bit Philips I2S, mono duplicated into both slots; the engine mixes at 22050 Hz and resamples to 48 kHz ([output stage](../../software/audio_engine.md#output-stage)); the audio task runs on core 1 ([audio task core](../../software/audio_engine.md#audio-task-core)); an external UDA1334A stereo DAC on the same I2S pins is the profile `waveshare_none_esp32p4devkit_ili9341_uda1334a`
- **RGB LED**: None (`CONFIG_PRG32_PIN_RGB_LED=-1`, `CONFIG_PRG32_PIN_SHARED_RGB_LED=-1`)
- **Configuration Profile**: `profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_ili9341_es8311`, with `profiles/sdkconfig.defaults.esp32p4`

## Pinout and Wiring

### Display (ILI9341 SPI TFT)

| ESP32-P4 GPIO | ILI9341 Signal | Description |
|---|---|---|
| 3V3 | VCC | 3.3V Logic Supply |
| GND | GND | Ground |
| GPIO5 | MOSI / SDI | SPI Master Out Slave In |
| Not wired (-1) | MISO / SDO | Not used: the firmware reads `ff` for the panel ID |
| GPIO4 | SCLK / SCK | SPI Serial Clock, 27 MHz |
| GPIO6 | CS | Display Chip Select (active-low) |
| GPIO3 | DC | Data / Command Select |
| GPIO2 | RST / RESET | Hardware Reset (active-low) |
| GPIO1 | BL / LED | Backlight; wired directly for now, which flickers (see below) |

The SPI clock is the 27 MHz of the ESP32-C6 profiles. The P4's default SPI
clock source, the 40 MHz crystal, allows at most 20 MHz, so the firmware takes
the 480 MHz system PLL instead (`PRG32_PORT_LCD_SPI_CLK_SRC` in
`components/prg32/prg32_port.h`); the boot log shows `LCD SPI clock: 26666 kHz`.

**Backlight: switch it from 3V3, do not power it from a GPIO.** With the
panel's LED pin wired straight to a P4 GPIO the picture flickered next to an
ESP32-C6, even on a static screen: on GPIO26 and again on GPIO1, both at the
strongest drive. With the LED pin on 3V3 the panel was steady. A faster SPI
clock, Wi-Fi off, and checking that nothing else drives GPIO6 changed
nothing ([evidence](../../../evidence/p4-display-flicker-2026-12-04/checks.txt)).
The ESP32-C6 profiles power the LED from a GPIO without this problem; why the
P4's outputs cannot was not traced.

So the LED current comes from 3V3 through a switch that GPIO1 controls. On
common ILI9341 modules the LED pin is the high side of the backlight, so the
switch sits between 3V3 and the LED pin (for example a P-channel MOSFET or a
PNP transistor). If the switch turns the backlight on when GPIO1 is low, set
`CONFIG_PRG32_LCD_BACKLIGHT_ACTIVE_LEVEL=0`. Without the switch, wire the LED
pin to 3V3 and set `CONFIG_PRG32_PIN_LCD_BL=-1` (always on).

**Current bring-up wiring (2026-12-04):** the LED pin is wired directly to
GPIO1, without the switch, so the flicker described above is expected; the
switched wiring has not been tried yet.

### Controls: Analog Joystick & Buttons

The firmware enables internal pull-ups on every button input. A press shorts
the pin to GND; no external pull-up resistors are needed.

| ESP32-P4 GPIO | Input Signal | Description |
|---|---|---|
| GPIO21 | Joystick X (VRx) | ADC1 channel 5, 3.3V only |
| GPIO22 | Joystick Y (VRy) | ADC1 channel 6, 3.3V only |
| GPIO23 | Joystick click (SW) | Push switch to GND; reads as **A** |
| GPIO33 | A | Action button A (shared with the I3C connector) |
| GPIO46 | B | Action button B / BACK |
| GPIO47 | C | Action button C |
| GPIO48 | D | Action button D |
| Not wired (-1) | START / SELECT | No button: menus accept with A; press START remotely with `python3 -m prg32 esp32p4 key START --port PORT` |
| Not wired (-1) | L, R | No bumpers |
| Not wired (-1) | SETUP | No setup button (`CONFIG_PRG32_PIN_SETUP=-1`) |

The joystick potentiometers take 3.3V and GND from the header. The rest
position is measured at boot (X=1684, Y=1640 on the bring-up board), and
the direction threshold is 40 % (`CONFIG_PRG32_JOYSTICK_DIRECTION_THRESHOLD=40`);
see [joystick](../joystick.md) for the scaling and dead zone.

### Audio: Onboard ES8311 Codec (default)

`CONFIG_PRG32_AUDIO_ES8311` (the default on the ESP32-P4) sets up the codec
over I2C at boot and sends I2S to it. The codec drives the board's speaker
amplifier.

| ESP32-P4 GPIO | ES8311 Signal | Description |
|---|---|---|
| GPIO7 | I2C SDA | Codec control (address 0x18), 100 kHz |
| GPIO8 | I2C SCL | Codec control |
| GPIO13 | MCLK | Master clock, 256 x sample rate (12.288 MHz at 48 kHz) |
| GPIO12 | BCLK / SCLK | I2S bit clock |
| GPIO10 | WS / LRCK | I2S word select |
| GPIO9 | DSDIN | I2S data to the codec |
| GPIO53 | PA enable | Speaker amplifier enable (high = on) |

### Audio: External MAX98357A (option)

Choosing **PRG32 Audio > Audio output device > MAX98357A**
(`CONFIG_PRG32_AUDIO_MAX98357A`) in menuconfig sends I2S to the header
instead and skips the ES8311 setup.

| ESP32-P4 GPIO | MAX98357A Pin | Description |
|---|---|---|
| 5V (if the breakout supports it) | VIN | Amplifier supply |
| GND | GND | Board ground |
| GPIO20 | BCLK | I2S bit clock |
| GPIO27 | LRC / WS | I2S word select |
| GPIO32 | DIN | I2S data (shared with the I3C connector) |
| Not wired (-1) | SD / MODE | Strap for the channel ([channel modes](../audio.md#channel-mode-voltage-thresholds-sd--mode)); not driven by a GPIO |
| — | OUT+ / OUT- | Speaker across the two outputs |

Mono only: the mixer duplicates the mono stream into both I2S slots.

### Audio: External UDA1334A Stereo DAC (option)

The profile `waveshare_none_esp32p4devkit_ili9341_uda1334a` (former build: `--audio uda1334`)
sets `CONFIG_PRG32_AUDIO_UDA1334=y` and `CONFIG_PRG32_AUDIO_MODE_STEREO=y`, which
sends stereo I2S on this profile's I2S pins to a UDA1334A breakout such as the
Adafruit I2S Stereo Decoder, instead of the onboard ES8311 codec. No MCLK is sent and no codec is set
up: the DAC's PLL follows WS, from 16 to 50 kHz, which covers this build's
rate ([UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac)).

```bash
python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_ili9341_uda1334a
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


### Not Used by This Profile

| Signal | Setting |
|---|---|
| Buzzer | `CONFIG_PRG32_PIN_BUZZER=-1` |
| RGB LED | `CONFIG_PRG32_PIN_RGB_LED=-1`, `CONFIG_PRG32_PIN_SHARED_RGB_LED=-1` |
| Wi-Fi | Through the onboard ESP32-C6 over SDIO, GPIO 14 to 19 and reset GPIO 54, which this profile leaves free ([ESP32-P4 Wi-Fi](../../usage/esp32p4.md#wi-fi-and-bluetooth-through-the-esp32-c6)) |

### GPIO Usage Summary

Every GPIO this profile uses. Other header pins are not used by PRG32; the
header itself is not listed here because its full pin map was not verified.

| ESP32-P4 GPIO | Function |
|---|---|
| GPIO1 | LCD backlight |
| GPIO2 | LCD RST |
| GPIO3 | LCD DC |
| GPIO4 | LCD SCLK |
| GPIO5 | LCD MOSI |
| GPIO6 | LCD CS |
| GPIO7 | ES8311 I2C SDA |
| GPIO8 | ES8311 I2C SCL |
| GPIO9 | ES8311 I2S data |
| GPIO10 | ES8311 I2S WS |
| GPIO12 | ES8311 I2S BCLK |
| GPIO13 | ES8311 MCLK |
| GPIO20 | MAX98357A or UDA1334A BCLK (option) |
| GPIO21 | Joystick X (ADC1 CH5) |
| GPIO22 | Joystick Y (ADC1 CH6) |
| GPIO23 | Joystick click (A) |
| GPIO28, 29, 30 | Ethernet RMII RXDV, RXD0, RXD1 |
| GPIO31 | Ethernet MDC |
| GPIO27 | MAX98357A or UDA1334A WS (option) |
| GPIO32 | MAX98357A or UDA1334A DIN (option); I3C connector |
| GPIO33 | Button A; I3C connector |
| GPIO34, 35 | Ethernet RMII TXD0, TXD1 |
| GPIO37 | UART0 TX (console, device protocol, esptool) |
| GPIO38 | UART0 RX |
| GPIO46 | Button B |
| GPIO47 | Button C |
| GPIO48 | Button D |
| GPIO49, 50 | Ethernet RMII TXEN, REF_CLK (input) |
| GPIO51 | Ethernet PHY reset |
| GPIO52 | Ethernet MDIO |
| GPIO53 | ES8311 speaker amplifier enable |
| GPIO39, 40, 41, 42 | microSD D0 to D3 (SDMMC slot 0) |
| GPIO43 | microSD CLK |
| GPIO44 | microSD CMD |

### Board Resource Matrix

The DEV-KIT's own allocation of ESP32-P4 GPIOs, from Waveshare's GPIO table
for the ESP32-P4-Module-DEV-KIT (docs.waveshare.com, read on 2026-12-03), and
what PRG32 does with each. The schematic PDF was not read.

| Resource | GPIOs (Waveshare table) | PRG32 use |
|---|---|---|
| ES8311 codec I2C (shared with the DSI/CSI connectors) | SDA 7, SCL 8 | Codec control |
| ES8311 I2S | DOUT 9, LRCK 10, DIN 11, BCLK 12, MCLK 13 | Output on 9, 10, 12, 13; DIN (microphone) unused |
| Speaker amplifier enable (PA_CTRL) | 53 | Switched on with the codec |
| ESP32-C6 companion, SDIO | D0-D3 14-17, CLK 18, CMD 19 | ESP-Hosted Wi-Fi ([ESP32-P4](../../usage/esp32p4.md#wi-fi-and-bluetooth-through-the-esp32-c6)) |
| ESP32-C6 enable (C6_EN) | 54 | Reset by ESP-Hosted at boot |
| ESP32-C6 extra line (C6_GPIO2) | 6 | Also the profile's LCD CS (below) |
| Ethernet RMII (IP101 PHY) | RXDV 28, RXD0 29, RXD1 30, TXD0 34, TXD1 35, TXEN 49, REF_CLK 50 | [Ethernet](../../usage/network.md#ethernet), ESP-IDF defaults |
| Ethernet management and reset | MDC 31, MDIO 52, PHY_RST 51 | Profile options; PHY at address 1 |
| BOOT key | 35 (shared with Ethernet TXD1) | Not read by PRG32 |
| UART0 (CH343 bridge) | TX 37, RX 38 | Console, device protocol, esptool |
| microSD (SDIO 3.0) | D0-D3 39-42, CLK 43, CMD 44, power 45 | [microSD card](../sd_card.md) since 2026-12-13 (`CONFIG_PRG32_SD_CARD`): SDMMC slot 0, 4 bits at 20 MHz, I/O powered by on-chip LDO channel 4 as in Waveshare's SD example; GPIO45 is not driven. Not yet run with a card |
| Full-speed USB (USB1P1) | N 24, P 25 | Not used yet |
| USB-A OTG high-speed port | Dedicated pins; a jumper picks HOST (port 1, the lower socket next to Ethernet, wired directly) or DEVICE (ports 2 to 4 through the CH334 hub), per [Waveshare's FAQ](https://docs.waveshare.com/ESP32-P4-Module-DEV-KIT/FAQ) | USB host for HID game controllers, keyboards, and mice (`CONFIG_PRG32_USB_HID`): jumper on HOST, device in port 1; a joypad worked there on 2026-12-04 ([USB game controllers](../usb_gamepad.md)); a mouse and a wireless keyboard-and-mouse receiver worked there on 2026-12-05 ([USB keyboards and mice](../usb_keyboard_mouse.md)) |
| MIPI-DSI (2 lanes) and MIPI-CSI | Dedicated pins | No DSI panel attached; not used |
| Free on the table | 0-5, 20-23, 26, 27, 32, 33, 36, 46-48 | Display (backlight on 1), joystick, buttons, MAX98357A option; 26 is no longer used (backlight flicker) |

**GPIO6.** The table marks GPIO6 as the C6's GPIO2 line; this profile uses it
as the ILI9341 chip select. The display works (picture confirmed on
2026-12-03) and ESP-Hosted uses only the SDIO lines and C6_EN, so no conflict
showed up, but a C6 firmware that drives its GPIO2 would disturb the display.

**PSRAM.** The module's 32 MB in-package PSRAM (AP Memory, generation 4)
passed ESP-IDF's memory test in a separate probe. Since 2026-12-13 PRG32
enables it as a separate heap, at 200 MHz since 2026-12-14
([PSRAM on the ESP32-P4](../memory.md#psram-on-the-esp32-p4)).

## Power Distribution

The bring-up board was powered from the USB port of its USB-UART bridge.

| Net | Voltage | Connections |
|---|---:|---|
| 3V3 | 3.3V | ILI9341 VCC, joystick potentiometers |
| 5V | 5V | MAX98357A VIN, only if the breakout accepts 5V |
| GND | 0V | Every part; the buttons and the joystick switch close to GND |

Before powering: check that no 5V wire reaches GPIO21, GPIO22, or any
display pin, and that nothing is plugged into the I3C connector.

## Profile File

`profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_ili9341_es8311` sets the pins above and:

```text
CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1_ILI9341=y
CONFIG_PRG32_PINS_CONFIGURED=y
CONFIG_PRG32_PIN_PROFILE_NAME="p4devkit1_ili9341"
CONFIG_PRG32_LCD_SPI_CLOCK_HZ=27000000
CONFIG_PRG32_JOYSTICK_ANALOG=y
CONFIG_PRG32_JOYSTICK_DIRECTION_THRESHOLD=40
CONFIG_PRG32_START_BUTTON_REQUIRED=n
CONFIG_PRG32_ENABLE_LR_BUTTONS=n
CONFIG_PRG32_SD_CARD=y
CONFIG_PRG32_SD_SLOT=0
CONFIG_PRG32_SD_BUS_WIDTH=4
CONFIG_PRG32_SD_FREQ_KHZ=20000
CONFIG_PRG32_SD_CLK_GPIO=43
CONFIG_PRG32_SD_CMD_GPIO=44
CONFIG_PRG32_SD_D0_GPIO=39
CONFIG_PRG32_SD_D1_GPIO=40
CONFIG_PRG32_SD_D2_GPIO=41
CONFIG_PRG32_SD_D3_GPIO=42
CONFIG_PRG32_SD_LDO_CHANNEL=4
CONFIG_PRG32_SD_POWER_GPIO=-1
```

The `CONFIG_PRG32_SD_*` lines build the [microSD card](../sd_card.md) on
the board's socket (2026-12-13).

`CONFIG_PRG32_START_BUTTON_REQUIRED` (default `y`) makes the firmware halt
at boot when no START GPIO is set, which catches an incomplete ESP32-C6
profile; this board has no START button, so it turns the check off.

`profiles/sdkconfig.defaults.esp32p4` holds the chip settings: 16 MB flash,
the UART console, the ILI9341 driver, no streamed upload over HTTP
(`CONFIG_PRG32_GAME_UPLOAD_ENABLE` off: there is no network), the offline
multiplayer stub, the 48 kHz sample rate, and the audio task on core 1. The ES8311 output is the
Kconfig default on the ESP32-P4 (`components/prg32_audio/Kconfig`).

## Software & Build Selection

```bash
python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_ili9341_es8311
python3 -m prg32 esp32p4 flash --port /dev/cu.usbmodemXXXX
```

The direct ESP-IDF command:

```bash
idf.py --ccache -B build-esp32p4 -D SDKCONFIG=build-esp32p4/sdkconfig \
  -D "SDKCONFIG_DEFAULTS=profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32p4;profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_ili9341_es8311" \
  set-target esp32p4 build
```

In menuconfig (ESP32-P4 target only): `Component config` -> `PRG32 Framework`
-> `PRG32 Board Configuration` -> `Hardware Pin Profile` ->
`waveshare_none_esp32p4devkit_ili9341_es8311 (ESP32-P4 DEV-KIT, ILI9341, analog joystick, ES8311; formerly p4devkit1_ili9341)`
or `waveshare_none_esp32p4devkit_ili9341_uda1334a (ESP32-P4 DEV-KIT, ILI9341, analog joystick, UDA1334A DAC)`.

## History

- 2026-12-03: created in Phase B increment 1 from the wiring the user
  supplied; boot, native cartridge execution, hot replacement, and saves
  checked on the board.
- 2026-12-03: board resource matrix from Waveshare's GPIO table; every
  profile pin matches it; Ethernet options added; picture confirmed by eye;
  sound clean once I2S runs from the audio PLL.
- 2026-12-04: display SPI at 27 MHz from the system PLL; the backlight flickered
  when powered from GPIO26 or GPIO1 and was steady on 3V3: it moves to GPIO1
  through a switch from 3V3.
- 2026-12-13: PSRAM enabled; the microSD socket built in
  (`CONFIG_PRG32_SD_CARD`), not yet run with a card.

## Related Documentation

- [ESP32-P4 usage](../../usage/esp32p4.md): build, flash, upload, and what works
- [Platform primitives](../../software/platform_port.md): the P4 cache maintenance and execution window
- [ILI9341](../ili9341.md), [joystick](../joystick.md), [audio](../audio.md): component behaviour
