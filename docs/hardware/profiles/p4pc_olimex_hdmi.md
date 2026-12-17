# PRG32 Hardware Pin Profile: Olimex ESP32-P4-PC, HDMI

> **Profile ID** ([profile IDs](../../usage/profiles.md#profile-ids)):
> `olimex_none_esp32p4pc_lt8912b_es8311`, formerly `p4pc_olimex_hdmi`, which
> `python3 -m prg32 esp32p4 build -p p4pc_olimex_hdmi` still builds. The board
> brings out no I2S pins, so it has no UDA1334A variant.

This document specifies the pinout of the **`p4pc_olimex_hdmi`** hardware
profile (`profiles/sdkconfig.pins.olimex_none_esp32p4pc_lt8912b_es8311`): an
[Olimex ESP32-P4-PC](https://www.olimex.com/Products/IoT/ESP32-P4/ESP32-P4-PC/open-source-hardware)
that drives an HDMI monitor through its onboard LT8912B bridge, plays sound
through its ES8311 codec on the headphone jack, and talks to the computer
over its USB-C connector. The board is finished hardware: nothing is wired by
hand, and it has no joystick, no game buttons, and no Wi-Fi.

> [!IMPORTANT]
> Added on 2026-12-14 and run on a board
> ([record](../../../evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt)): it
> boots, the LT8912B reports its DSI input and turns HDMI on, the ES8311
> starts, and the device protocol uploads and runs a cartridge over USB-C;
> with MODDemo running, a person saw the picture on the HDMI monitor and
> heard the sound on the headphone jack. The
> [ESP32-P4 support status](../../usage/esp32p4.md#support-status) lists what
> it covers; the microSD card and an Ethernet cable are not tried, low-speed USB
> devices are not read behind the onboard hub (full-speed ones are) and there is no Wi-Fi on this board ([below](#usb-input-through-the-onboard-hub)). It builds
> only for the ESP32-P4 (`python3 -m prg32 esp32p4 build -p olimex_none_esp32p4pc_lt8912b_es8311`);
> the ESP32-C6 build refuses it.

*No figure: the board is a finished product; Olimex publishes its
[schematic](https://github.com/OLIMEX/ESP32-P4-PC/tree/main/HARDWARE).*

**Source of the pins.** Every pin below was read from the Olimex
ESP32-P4-PC **Rev.C** schematic (`HARDWARE/ESP32-P4-PC-Rev.C/ESP32-P4-PC_Rev_C.pdf`
in [github.com/OLIMEX/ESP32-P4-PC](https://github.com/OLIMEX/ESP32-P4-PC)),
with the schematic's net names, and checked against the configuration of
Olimex's ESP-IDF board demo (`SOFTWARE/ESP-IDF/p4_board_demo/sdkconfig.defaults`)
and the board's user manual. Another board revision may differ.

> [!WARNING]
> - **GPIO7 and GPIO8** are one I2C bus for the LT8912B (through level
>   shifters FET5 and FET6), the ES8311 codec (FET3 and FET4), and the HDMI
>   connector's DDC lines (HSDA and HSCL, through FET7 and FET8), so the
>   monitor's EDID memory (0x50) is on it too. Do not add devices at 0x18,
>   0x48 to 0x4A, or 0x50.
> - **GPIO24 and GPIO25** are the USB Serial/JTAG D- and D+ of the USB-C
>   connector: the console, the device protocol, and esptool. Do not use them.
> - **Do not power the board from USB and PoE at once.** Olimex's manual: the
>   POEv3 add-on is not isolated, and USB plus PoE can damage the board or
>   the computer.
> - **HDMI and the external MIPI-DSI connector share the same DSI lanes.**
>   Do not plug a DSI panel in while this profile drives HDMI.
> - **GPIO14 to 19 and GPIO54** are driven at boot by the ESP-Hosted driver
>   every ESP32-P4 build carries ([No Wi-Fi](#no-wi-fi)); keep them free.

## Overview

- **Architecture Target**: ESP32-P4 (ESP32-P4NRW32 module, chip revision v1.3, 16 MB flash, 32 MB PSRAM)
- **Board**: Olimex ESP32-P4-PC Rev.C
- **Display**: HDMI through the onboard LT8912B MIPI-DSI to HDMI bridge (U12), 2 DSI lanes at 1200 Mbit/s; 1280x720 60 Hz (16:9), console image tripled to 960x720 between black bars ([LT8912B guide](../lt8912b_hdmi.md#output-modes))
- **Input Type**: None wired (`CONFIG_PRG32_JOYSTICK_NONE=y`); the device protocol KEY message over USB-C; USB HID through the onboard hub for full-speed devices only ([USB input through the onboard hub](#usb-input-through-the-onboard-hub))
- **Action Buttons**: None wired; START is not required (`CONFIG_PRG32_START_BUTTON_REQUIRED=n`)
- **Bumper Buttons**: None (`CONFIG_PRG32_ENABLE_LR_BUTTONS=n`)
- **Audio**: Onboard ES8311 codec (U8) to the 3.5 mm headphone jack; no speaker amplifier
- **RGB LED**: None (`CONFIG_PRG32_PIN_RGB_LED=-1`, `CONFIG_PRG32_PIN_SHARED_RGB_LED=-1`)
- **Storage**: onboard microSD socket (`CONFIG_PRG32_SD_CARD=y`, [microSD card](../sd_card.md))
- **Network**: onboard Ethernet (IP101 PHY); no Wi-Fi
- **Console and device protocol**: the USB-C connector, which is the chip's USB Serial/JTAG port (`CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG=y`)
- **Configuration Profile**: `profiles/sdkconfig.pins.olimex_none_esp32p4pc_lt8912b_es8311`, with `profiles/sdkconfig.defaults.esp32p4`

## Pinout and Wiring

### Display: Onboard LT8912B MIPI-DSI to HDMI Bridge

| ESP32-P4 signal | LT8912B signal (schematic net) | Description |
|---|---|---|
| MIPI-DSI clock lane | MIPIRX_CKP/CKN (`DSI_CLKP`, `DSI_CLKN`) | Shared with the external DSI connector |
| MIPI-DSI data lanes 0 and 1 | MIPIRX0, MIPIRX1 (`DSI_DATA0P/N`, `DSI_DATA1P/N`) | Two lanes at 600 Mbit/s each; lanes 2 and 3 of the bridge are not connected |
| GPIO7 | S_SDA (`LT8912_SDA`, through FET6) | Bridge registers (0x48, 0x49, 0x4A), 100 kHz; shared with the ES8311 and the HDMI DDC |
| GPIO8 | S_SCL (`LT8912_SCL`, through FET5) | Same bus |
| Not wired (-1) | RESET_N | 10k pull-up (R85) and 100 nF (C105) to ground: a power-on reset, no GPIO |
| ESP_LDO_VO3 (2.5 V, "2V5(MIPI)") | — | The chip's MIPI D-PHY supply, on-chip LDO channel 3, which the driver turns on |
| — | HDMI connector | Video only: no sound on HDMI. Hot-plug detect (`HPD_DET`) goes to the bridge, not to a GPIO |

Olimex gives 1920x1080 at 30 Hz and 1280x800 at 60 Hz as the most the HDMI
output can do; PRG32 uses 1280x720 at 60 Hz, with the console image
tripled to 960x720 between black bars. The 800x600 mode is still available
([output modes](../lt8912b_hdmi.md#output-modes)).

| ILI9341 signal | Setting |
|---|---|
| SCLK, MOSI, MISO, CS, DC, RST | Not wired (-1) |
| Backlight | Not wired (`CONFIG_PRG32_PIN_LCD_BL=-1`) |

### Controls

| ESP32-P4 GPIO | Input Signal | Description |
|---|---|---|
| Not wired (-1) | Joystick X, Y, click | No joystick (`CONFIG_PRG32_JOYSTICK_NONE=y`) |
| Not wired (-1) | A, B, C, D | No buttons |
| Not wired (-1) | START / SELECT | No button: `python3 -m prg32 esp32p4 key START --port PORT` |
| Not wired (-1) | L, R | No bumpers |
| Not wired (-1) | SETUP | No setup button (`CONFIG_PRG32_PIN_SETUP=-1`) |
| GPIO35 (not used) | BOOT button | Also Ethernet RMII TXD1, so not a game button |
| EXT1 pins 4 and 6 (GPIO26, GPIO27), with a USB-A socket wired by you | USB HID | Off by default; `CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT=y`: [USB-A socket on header EXT1](#usb-a-socket-on-header-ext1-low-speed-devices) |
| USB-A ports 1 to 4 (USB-OTG host limited to full speed, behind the FE1.1s hub U7) | USB HID | Full-speed keyboard and mouse found (one receiver); low-speed devices not read: [USB input through the onboard hub](#usb-input-through-the-onboard-hub) |

### USB input through the onboard hub

All four USB-A sockets sit behind the board's FE1.1s high-speed hub (U7,
reset `HUB_RST#` on GPIO21, pulled up by R54 so the hub runs). ESP-IDF 5.5
has no transaction translator on the ESP32-P4, so behind a hub running at
high speed no full- or low-speed device is reached. The profile therefore
turns on hub support (`CONFIG_USB_HOST_HUBS_SUPPORTED=y`) and limits the
host port to full speed (`CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY=y`): the hub
then works as a full-speed hub, which needs no transaction translator.
Boot log: `USB host port limited to full speed (onboard hub)`.

Two hub-port timings are raised from the ESP-IDF defaults, because a
full-speed receiver otherwise failed its first descriptor request in about
half the boots (it returned no data, or `USBH: Dev 0 EP 0 Error`):

| Option | ESP-IDF default | Profile |
|---|---|---|
| `CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS` (wait after a port reset) | 30 ms | 100 ms |
| `CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_MS` (wait after a port is powered; `..._ENABLE=y`) | the hub's own value, 100 ms here | 500 ms |

With 100 ms recovery alone the receiver was found in 2 of 4 boots; with
both, in 6 of 6. The cost is about half a second more at boot before USB
devices appear.

What ran on the board on 2026-12-14
([record](../../../evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt)):

| Device behind the hub | Result |
|---|---|
| The hub itself | Enumerates at full speed, and reports the device on its port 2 |
| The A500 Mini Joypad (`1c59:0026`, **low speed**; read in the DEV-KIT's direct port 1 on 2026-12-04) | **Not read**: its first descriptor request fails (`ENUM: Bad transfer status 1: CHECK_SHORT_DEV_DESC`, `EXT_PORT: [1:2] Port disabled`). Longer hub-port delays (100 ms reset recovery, 500 ms power-on) changed nothing |
| A Speedlink Competition Pro Extra USB joystick (**low speed**, per the log; its ID is not read) | **Not read**: the same four lines |
| A wireless keyboard and mouse receiver (`24ae:1006`, **full speed**: one mouse and two keyboard interfaces) | **Found** in 6 of 6 boots with the timings above: `USB mouse connected` and two `USB keyboard connected` lines; key presses not yet checked |
| A **full-speed** game controller | Not tried yet |

Low-speed devices behind a full-speed hub need a preamble on every
transaction; ESP-IDF supports this path but marks it with a known
limitation (IDF-12986), and on this board it fails at the first transfer for both low-speed
pads tried, although ESP-IDF sets the channel's low-speed-device bit
(`usb_dwc_ll_hcchar_set_lspddev`), so it is not a missing PRG32 setting.
Many wired keyboards, mice, and cheap game controllers are low speed: for them,
wire a USB-A socket to header EXT1
([below](#usb-a-socket-on-header-ext1-low-speed-devices)), or press keys with
the device protocol: `python3 -m prg32 esp32p4 key A --port PORT`
([USB game controllers, limits](../usb_gamepad.md#limits)).

### USB-A Socket on Header EXT1 (low-speed devices)

The ESP32-P4 has a second USB-OTG controller, full speed only, with its own
PHY on GPIO26 (D-) and GPIO27 (D+) (`USB1P1_1N/P`; the USB-C port's
USB Serial/JTAG uses the other PHY, GPIO24/25). These pins reach the 20-pin
header EXT1, which the board ships unpopulated (`NA(HN2x10)`). A USB-A
socket wired there reaches a low-speed controller with no hub in between.

| EXT1 pin | Signal | USB-A socket pin |
|---|---|---|
| 2 | +5V | 1 (VBUS) |
| 4 | GPIO26 (`GPIO26/USB1P1_1N`) | 2 (D-) |
| 6 | GPIO27 (`GPIO27/USB1P1_1P`) | 3 (D+) |
| 3 | GND | 4 (GND) |

Keep the D- and D+ wires short and twisted together. The header has no
current limit or ESD protection on these lines: use it for one controller,
not a hub with its own load.

Then turn on **PRG32 Framework > USB host on the second, full-speed USB-OTG
port** (`CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT=y`) and rebuild:

```bash
python3 -m prg32 esp32p4 build -p olimex_none_esp32p4pc_lt8912b_es8311
idf.py --ccache -B build-esp32p4 -D SDKCONFIG=build-esp32p4/sdkconfig menuconfig   # turn the option on
python3 -m prg32 esp32p4 build -p olimex_none_esp32p4pc_lt8912b_es8311 -s -k
python3 -m prg32 esp32p4 flash --port PORT
```

or add `CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT=y` to your
`profiles/sdkconfig.defaults.local` (not tracked by git). ESP-IDF drives one
USB-OTG controller at a time, so the four onboard USB-A sockets are then not
used, and `CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY` no longer applies. Boot log:
`USB host on the full-speed USB-OTG port (GPIO26 D-, GPIO27 D+)`.

On 2026-12-14 this build booted on the board with nothing wired to EXT1: the
host started on that port, the hub was no longer used, and the device
protocol on USB-C still answered. A controller on EXT1 has **not** been tried
([record](../../../evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt)).

### Audio: Onboard ES8311 Codec

| ESP32-P4 GPIO | ES8311 Signal (schematic net) | Description |
|---|---|---|
| GPIO7 | CDATA/SDA (`GPIO7\I2C_SDA`, through FET4) | Codec control, address 0x18 (CE/AD0 low); shared with the LT8912B |
| GPIO8 | CCLK/SCL (`GPIO8\I2C_SCL`, through FET3) | Codec control |
| GPIO13 | MCLK (`GPIO13\I2S_MCLK`) | Master clock |
| GPIO12 | SCLK (`GPIO12\I2S_SCLK`) | I2S bit clock |
| GPIO10 | LRCK (`GPIO10\I2S_LRCK`) | I2S word select |
| GPIO9 | DSDIN (`GPIO9\I2S_DSDIN`) | I2S data to the codec |
| GPIO11 (not used) | ASDOUT (`GPIO11\I2S_ASDOUT`) | I2S data from the codec (microphone); PRG32 does not record |
| GPIO6 (not driven) | `GPIO6\CODEC_PWR_DIS#` | Enables the codec's LDO (VR2); a 4.7k pull-up (R49) keeps it on while the firmware leaves the pin alone |
| Not wired (-1) | PA enable | No speaker amplifier: OUTP and OUTN go to the headphone jack (PJ-320D) |

The MAX98357A option of the other P4 profiles has no pins on this board
(`CONFIG_PRG32_AUDIO_I2S_*=-1`). Behaviour: [audio](../audio.md#esp32-p4-es8311-codec).

### Audio: External UDA1334A Stereo DAC (not available)

This profile sets no I2S header pins (`CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO`,
`CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO`, and `CONFIG_PRG32_AUDIO_I2S_DATA_GPIO`
are `-1`), so there is no `olimex_none_esp32p4pc_lt8912b_uda1334a` profile and
`python3 -m prg32 esp32p4 build -p olimex_none_esp32p4pc_lt8912b_es8311 --audio uda1334` is refused. Sound comes from the ES8311 on the headphone jack
([UDA1334A stereo DAC](../audio.md#uda1334a-stereo-dac)).

### Ethernet (onboard)

| ESP32-P4 GPIO | Signal (schematic net) |
|---|---|
| GPIO31 | MDC |
| GPIO52 | MDIO |
| GPIO51 | PHY reset (`PHY_RSTN`) |
| GPIO28, 29, 30 | RMII RXDV, RXD0, RXD1 |
| GPIO34, 35 | RMII TXD0, TXD1 (GPIO35 is also the BOOT button) |
| GPIO49, 50 | RMII TXEN, REF_CLK (`RMII_CLK`) |

IP101 PHY at address 1 (`CONFIG_PRG32_ETHERNET_PHY_ADDR=1`); see
[Ethernet](../../usage/network.md#ethernet).

### microSD Card

The onboard microSD socket, on SDMMC slot 0 with a 4-bit bus at 20 MHz
(`CONFIG_PRG32_SD_CARD=y`). The pins' supply (the chip's VDDPST_5) and the
card's 4.7k pull-ups take ESP_LDO_VO4, on-chip LDO channel 4
(`CONFIG_PRG32_SD_LDO_CHANNEL=4`). The card's 3.3 V comes through P-MOS FET1,
whose gate is `SD1_PWR_EN` on GPIO45: low powers the card
(`CONFIG_PRG32_SD_POWER_ON_LEVEL=0`), and a 10k pull-down (R3) keeps it on
before the firmware drives the pin. Behaviour, folders and limits:
[microSD card](../sd_card.md).

| ESP32-P4 GPIO | Card Signal | Description |
|---|---|---|
| GPIO39 | D0 (`SD1_D0`) | Data 0 |
| GPIO40 | D1 (`SD1_D1`) | Data 1 |
| GPIO41 | D2 (`SD1_D2`) | Data 2 |
| GPIO42 | D3 (`SD1_D3`) | Data 3 |
| GPIO43 | CLK (`SD1_CLK`) | Clock |
| GPIO44 | CMD (`SD1_CMD`) | Command |
| GPIO45 | Power switch (`SD1_PWR_EN`) | `CONFIG_PRG32_SD_POWER_GPIO=45`, active low |
| GPIO3 (not used) | Card detect (`GPIO3\SD_DET`) | PRG32 does not read it |

### Console and Device Protocol

| ESP32-P4 pin | Signal | Description |
|---|---|---|
| GPIO24, GPIO25 | USB Serial/JTAG D-, D+ | The USB-C connector: console, [device protocol](../../software/usb_protocol.md), esptool, JTAG |
| GPIO37 | UART0 TX | Console copy on the GPIO header only (no USB-UART bridge on the board) |
| GPIO38 | UART0 RX | 4.7k pull-up (R33); header only |

### No Wi-Fi

The ESP32-P4 has no radio, and this board has no companion chip. Every
ESP32-P4 build still carries ESP-Hosted, which the DEV-KIT uses for Wi-Fi
through its ESP32-C6, and it starts by itself at boot: it pulses GPIO54 as
the companion's reset and tries SDIO slot 1 on GPIO14 to 19
(`H_SDIO_DRV: card init failed`). PRG32's Wi-Fi start then fails
(`prg32_wifi: wifi init failed`) and tries again, about every 3.4 s, for as
long as the 25 s boot log ran
([boot console](../../../evidence/p4pc-olimex-hdmi-2026-12-14/boot_console.txt)).
The board keeps running and answers the device protocol meanwhile; Wi-Fi
services (Store, scores, multiplayer, the HTTP API over Wi-Fi) are not
available, and Ethernet is the board's network.

A USB Wi-Fi adapter does not help: on 2026-12-14 one in a USB-A socket
enumerated behind the hub (`148f:5370`, full speed, one vendor-specific
interface, class `0xff`) and nothing used it. ESP-IDF 5.5 has no driver for
USB Wi-Fi chips, and ESP-Hosted talks only to an Espressif companion chip
over SDIO, SPI, or UART. Wi-Fi on this board would need such a companion
(for example an ESP32-C6 running the ESP-Hosted slave firmware) wired to
free pins and configured in ESP-Hosted; this is not tried.

### Not Used by This Profile

| Signal | Setting |
|---|---|
| Buzzer | `CONFIG_PRG32_PIN_BUZZER=-1` |
| RGB LED | `CONFIG_PRG32_PIN_RGB_LED=-1`, `CONFIG_PRG32_PIN_SHARED_RGB_LED=-1` |
| User LED | GPIO2 (`GPIO2\User_Led`), not driven |
| Battery and external-power sense | GPIO20 (`BAT_SENSE`) and GPIO32 (`EXT_PWR_SEN`), not connected by default (Olimex manual) |
| UEXT SPI | GPIO4 SCK, GPIO53 MOSI, GPIO54 MISO, GPIO5 CS |
| UEXT I2C | GPIO22 SDA2, GPIO23 SCL2 |

### GPIO Usage Summary

| ESP32-P4 GPIO | Function |
|---|---|
| GPIO2 | User LED (not driven) |
| GPIO3 | microSD card detect (not read) |
| GPIO4, 5 | UEXT SPI SCK, CS; free |
| GPIO6 | ES8311 supply enable, left as input (pulled up) |
| GPIO7 | I2C SDA (LT8912B, ES8311, HDMI DDC) |
| GPIO8 | I2C SCL (LT8912B, ES8311, HDMI DDC) |
| GPIO9 | ES8311 I2S data |
| GPIO10 | ES8311 I2S WS |
| GPIO11 | ES8311 I2S data from the codec (not used) |
| GPIO12 | ES8311 I2S BCLK |
| GPIO13 | ES8311 MCLK |
| GPIO14 to 19 | Header; ESP-Hosted's SDIO attempt at boot |
| GPIO20 | Battery sense (not connected by default); free |
| GPIO21 | USB hub reset (`HUB_RST#`, pulled up) |
| GPIO22, 23 | UEXT I2C SDA2, SCL2; free |
| GPIO24, 25 | USB Serial/JTAG (USB-C) |
| GPIO26, 27 | Full-speed USB PHY D-, D+ (`USB1P1_1N/P`) on EXT1 pins 4 and 6; the USB host with `CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT=y`, otherwise free |
| GPIO28, 29, 30 | Ethernet RMII RXDV, RXD0, RXD1 |
| GPIO31 | Ethernet MDC |
| GPIO32 | External power sense (not connected by default); free |
| GPIO33 | Header; free |
| GPIO34, 35 | Ethernet RMII TXD0, TXD1 (GPIO35: BOOT button) |
| GPIO36 | Header; free |
| GPIO37 | UART0 TX (header) |
| GPIO38 | UART0 RX (header) |
| GPIO39, 40, 41, 42 | microSD D0 to D3 (SDMMC slot 0) |
| GPIO43 | microSD CLK |
| GPIO44 | microSD CMD |
| GPIO45 | microSD power switch (active low) |
| GPIO46, 47, 48 | Header; free |
| GPIO49, 50 | Ethernet RMII TXEN, REF_CLK |
| GPIO51 | Ethernet PHY reset |
| GPIO52 | Ethernet MDIO |
| GPIO53 | UEXT SPI MOSI; free |
| GPIO54 | UEXT SPI MISO; ESP-Hosted's reset pulse at boot |
| MIPI-DSI | LT8912B (clock lane, data lanes 0 and 1) |

## Power Distribution

The board takes 5 V from the USB-C connector, from the POEv3 add-on through
the `POE_PWR1` header, or from a 3.7 V Li-Po on `BAT1` through step-up U14
(Olimex manual). The LT8912B runs from its own 1.8 V LDO (VR1) and the
ES8311 from its own 3.3 V LDO (VR2). Before the first PRG32 boot, check the
slot and save region (0x210000 to 0x6B0000, 32 slots) is blank or erase it once
([Find the port and flash](../../usage/esp32p4.md#find-the-port-and-flash)).

## Profile File

`profiles/sdkconfig.pins.olimex_none_esp32p4pc_lt8912b_es8311` sets every pin in the tables
above, the LT8912B display at 1280x720 (`CONFIG_PRG32_DISPLAY_LT8912B=y`,
`CONFIG_PRG32_LT8912B_MODE_1280X720=y`), no joystick and
no START requirement, Ethernet, and the microSD card. It also sets the console
and the protocol port:

```text
CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y
# CONFIG_ESP_CONSOLE_SECONDARY_NONE is not set
CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG=y
CONFIG_USB_HOST_HUBS_SUPPORTED=y
CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY=y
CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS=100
CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_ENABLE=y
CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_MS=500
```

so the console goes to UART0 (the header) and USB Serial/JTAG, and the
device protocol runs on USB Serial/JTAG, as on an ESP32-C6 board; and the USB
host runs at full speed with hub support
([USB input through the onboard hub](#usb-input-through-the-onboard-hub)). Everything
else comes from `profiles/sdkconfig.defaults` and
`profiles/sdkconfig.defaults.esp32p4`: 16 MB flash, chip revisions below
3.0, 32 MB PSRAM at 200 MHz (it holds the 1.44 MB HDMI frame), 48 kHz audio,
32 voices.

## Software & Build Selection

```bash
python3 -m prg32 esp32p4 build -p olimex_none_esp32p4pc_lt8912b_es8311
python3 -m prg32 esp32p4 ports                     # lists the board under "Espressif USB Serial/JTAG ports"
python3 -m prg32 esp32p4 flash --port PORT
python3 -m prg32 esp32p4 upload game.prg32 --port PORT --slot cart1 --command run
python3 -m prg32 esp32p4 key START --port PORT
```

The direct ESP-IDF build:

```bash
idf.py --ccache -B build-esp32p4 -D SDKCONFIG=build-esp32p4/sdkconfig \
  -D "SDKCONFIG_DEFAULTS=profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.esp32p4;profiles/sdkconfig.pins.olimex_none_esp32p4pc_lt8912b_es8311" \
  set-target esp32p4 build
```

In menuconfig: `Component config` -> `PRG32 Framework` ->
`PRG32 Board Configuration` -> `Hardware Pin Profile` ->
`olimex_none_esp32p4pc_lt8912b_es8311 (Olimex ESP32-P4-PC, onboard LT8912B HDMI, ES8311; formerly p4pc_olimex_hdmi)`
(shown only for the ESP32-P4 target).

esptool resets the board through USB Serial/JTAG by itself; the PRG32 tools
open the port without toggling DTR and RTS one at a time, which would reset it.

## History

- 2026-12-14: profile added from the Olimex Rev.C schematic, with the
  device protocol on USB Serial/JTAG (`CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG`,
  new). Built, flashed, and run on a board; the HDMI picture and the
  headphone sound confirmed by a person
  ([record](../../../evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt)).
- 2026-12-14: hub support and a full-speed host port
  (`CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY`, new), after the user reported the
  game controller was not recognized; the hub now enumerates, a low-speed
  controller behind it still fails.
- 2026-12-14: `CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT` (new, off by default):
  the USB host on the second, full-speed USB-OTG port, wired by the user to
  header EXT1, for low-speed controllers; booted, no controller tried yet.
- 2026-12-14: longer hub-port reset recovery (100 ms) and power-on delay
  (500 ms); a full-speed keyboard and mouse receiver behind the hub is found
  in every boot.
- 2026-12-14: a USB Wi-Fi adapter (`148f:5370`) is found behind the hub but
  not used: no driver ([No Wi-Fi](#no-wi-fi)).
- 2026-12-15: HDMI at 1280x720 (`CONFIG_PRG32_LT8912B_MODE_1280X720`), the
  console image tripled between black bars: a 16:9 TV stretched the 4:3
  800x600 picture to its whole width, also with a 4:3 AVI infoframe; see
  [output modes](../lt8912b_hdmi.md#output-modes)
  ([record](../../../evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt)).

## Related Documentation

- [HDMI through the LT8912B](../lt8912b_hdmi.md): mode, scaling, frame buffer, DSI bus, shared I2C
- [ESP32-P4](../../usage/esp32p4.md): build, flash, support status
- [Device protocol](../../software/usb_protocol.md)
- [Audio](../audio.md), [microSD card](../sd_card.md), [Ethernet](../../usage/network.md#ethernet)
- [USB game controllers](../usb_gamepad.md), [USB keyboards and mice](../usb_keyboard_mouse.md)
