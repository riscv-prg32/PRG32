# Hardware Availability

Reviewed: **2026-11-07**; ESP32-P4 boards added **2026-12-15**.

> [!IMPORTANT]
> **No agreement, no affiliation.** PRG32 is a public, open-source,
> open-hardware, non-profit research prototype. There is **no agreement,
> partnership, sponsorship, or other connection** between the University of
> Naples "Parthenope" (or the PRG32 project) and any company that sells
> hardware which could fit the PRG32 specification. Products listed here are
> pointers collected for students' convenience only. They are not endorsed,
> certified, or tested by the University or the PRG32 maintainers, and no one
> involved in PRG32 receives anything from their sale. Check every product
> against the [PRG32 specification](#what-fits-the-prg32-specification)
> before buying.

## What fits the PRG32 specification

A console runs the resident PRG32 firmware, so a board fits when it matches
one of the [pin profiles](profiles/README.md), or when you can write a new
profile for it:

| Part | Requirement | Reference |
|---|---|---|
| Microcontroller | Espressif ESP32-C6 (RV32IMAC), at least 4 MB flash, native USB exposed on GPIO12/GPIO13; or Espressif ESP32-P4, chip revision below 3.0, 16 MB flash ([ESP32-P4](../usage/esp32p4.md#support-status)) | [Memory](memory.md) |
| Display | ILI9341 SPI TFT, 320x240 landscape (PRG32 draws a 320x200 game area); on the ESP32-P4 also HDMI through an LT8912B bridge | [ILI9341](ili9341.md), [LT8912B HDMI](lt8912b_hdmi.md) |
| Input | Digital 5-way joystick or analog thumbstick, plus A/B (and optionally C, D, L, R) buttons on GPIO; on the ESP32-P4 also USB controllers, keyboards, and mice | [Joystick](joystick.md), [USB controllers](usb_gamepad.md) |
| Audio | One or two MAX98357A I2S amplifiers (mono or stereo); on the ESP32-P4 an ES8311 codec; optionally a UDA1334A stereo DAC with a line output ([UDA1334A](audio.md#uda1334a-stereo-dac)) | [Audio](audio.md) |

Other ESP32 chips (ESP32-C3, ESP32-S3, classic ESP32) are not substitutes for
the physical ESP32-C6 or ESP32-P4 configurations.

## Build it yourself

The canonical route is a breadboard build from the
[bill of materials and where to buy](where_to_buy.md), wired as in
[`breadboard1`](profiles/breadboard1.md) or
[`breadboard2`](profiles/breadboard2.md). The [PCB reference design](pcb/README.md)
(`pcb1`) is open hardware and can be fabricated by anyone.

## Third-party boards

| Product | Seller | What the seller's page states | Status for PRG32 |
|---|---|---|---|
| [MAYPAD](https://madaboutyou.it/maker32/maypad/) (also "MAYPAD + LCD" and "MAYPAD FULL") | Mad About You - MAY SRL, Naples, Italy | ESP32-C6 board with the PRG32 connections on board; describes the PRG32 hardware requirements | Not tested by the PRG32 maintainers; pin mapping to a PRG32 profile not verified |
| [ESP32-P4-Module DEV-KIT](https://docs.waveshare.com/ESP32-P4-Module-DEV-KIT/FAQ) | Waveshare | ESP32-P4 development kit with an ESP32-C6 companion for Wi-Fi, an ES8311 codec, and USB host ports | Profile [`p4devkit1_ili9341`](profiles/p4devkit1_ili9341.md), with an ILI9341, joystick and buttons wired by hand; supported since 2026-12-07 ([ESP32-P4 support status](../usage/esp32p4.md#support-status)) |
| [ESP32-P4-PC](https://www.olimex.com/Products/IoT/ESP32-P4/ESP32-P4-PC/open-source-hardware) | Olimex | Open-source-hardware ESP32-P4 board with HDMI output, an audio codec, and USB host ports | Profile [`p4pc_olimex_hdmi`](profiles/p4pc_olimex_hdmi.md): HDMI picture, headphone sound, and the device protocol on USB-C confirmed on the board on 2026-12-14 (pins from the Rev.C schematic); no Wi-Fi; low-speed USB controllers behind its hub are not read ([profile](profiles/p4pc_olimex_hdmi.md)) |

The table records what the seller's page said on the review date. Prices,
stock, and product contents are the seller's and can change; this page is not
a price or stock monitor.

To propose another product, open a pull request that adds a row with the link,
the seller, what the seller states, and what you verified (which profile you
flashed and which [setup checks](../usage/setup_verification.md) passed).
Keep the disclaimer above unchanged, and do not add affiliate links.
