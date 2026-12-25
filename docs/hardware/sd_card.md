# microSD Card (ESP32-P4)

The ESP32-P4 DEV-KIT has a microSD card socket. Since 2026-12-13 PRG32 can
use it to:

- keep cartridges on the card and run them straight from it;
- copy a card cartridge into a flash slot;
- download a Store game onto the card;
- give each cartridge a folder for its own files, through the
  [microSD ABI](../software/abi.md#files-on-the-microsd-card);
- let a cartridge list and run the cartridges of the card, since ABI 1.21
  ([the calls](../software/abi.md#cartridges-on-the-microsd-card)).

> [!WARNING]
> **Not checked with a card yet.** No microSD card was in the socket when this
> was written. The firmware builds, and a board with an empty socket boots and
> reports `NO CARD` ([evidence](../../evidence/p4-microsd-2026-12-13/checks.txt)).
> Mounting, reading and writing a card have **not** been run on hardware.

The socket's GPIOs are in the ESP32-P4 profiles, [`p4devkit1_ili9341`](profiles/p4devkit1_ili9341.md#board-resource-matrix)
[`p4devkit1_lt8912b`](profiles/p4devkit1_lt8912b.md#microsd-card), and [`p4pc_olimex_hdmi`](profiles/p4pc_olimex_hdmi.md#microsd-card), not here ([single source for pins](README.md)). The ESP32-C6 boards and QEMU
have no card slot. On those targets the ABI calls return
`PRG32_SD_ERR_UNAVAILABLE` and setup shows no MICROSD CARD entry.

## The Card

| Item | Rule |
|---|---|
| File system | FAT12, FAT16 or FAT32. FAT32 is the format Windows, macOS and Linux all read and write. exFAT is not supported: ESP-IDF's FAT driver is built without it, so format SDXC cards (64 GB and up) as FAT32. |
| Formatting | PRG32 never formats a card. A card it cannot read shows `NOT FAT`: format it on a computer. |
| Bus | 4 bits at 20 MHz, on SDMMC slot 0. ESP-Hosted's Wi-Fi uses slot 1 of the same controller, so releasing the card never stops the controller ([shared controller](../software/platform_port.md#storage-prg32_storage)). |
| Power | The I/O lines are powered by on-chip LDO channel 4, as in Waveshare's and Espressif's SD examples for this board. |
| Hot swap | Take a card out only after UNMOUNT CARD (setup) or `POST /api/sd?action=unmount`. A card taken out while mounted is noticed at the next card operation and unmounted. |

The card is mounted at boot, before Wi-Fi starts. If there is no card at
boot, it is mounted when MICROSD CARD is opened in setup, when the Store
writes to it, when a cartridge lists the card's cartridges, or on
`POST /api/sd?action=mount`.

## Folders

PRG32 makes these folders on a card it mounts:

```text
PRG32/
  CARTS/              cartridges: any file ending in .prg32
    snake.prg32
  DATA/               one folder per cartridge, for its microSD files
    org.prg32.snake/
      level1.txt
```

- **Cartridges** are ordinary `.prg32` files, the same files the CLI builds
  and the Store serves. Copy them into `PRG32/CARTS` from a computer.
  Up to 64 are listed. File names may use letters, digits, `.`, `_` and `-`,
  up to 63 characters.
- **A cartridge's files** live in `PRG32/DATA/<folder>`. The folder is the
  cartridge's application ID (its [save identity](../software/save_abi.md)),
  with any character a FAT name cannot hold replaced by `_`. A cartridge sees
  only its own folder and cannot name a path, so it cannot read another
  cartridge's files. The exception is `PRG32/CARTS`: since ABI 1.21 any
  cartridge may list the cartridges there and run one, but not read or change
  the files.

## Setup: MICROSD CARD

MICROSD CARD appears in the PRG32 SETUP main menu on builds with a card slot.
It lists the cartridges of `PRG32/CARTS` with their sizes and the free space.

| Key | Action |
|---|---|
| A | Run the cartridge from the card |
| SELECT | The cartridge's menu: RUN FROM CARD, COPY TO SLOT (choose `cart0` to `cart31`, the ESP32-P4's [32 slots](../software/cartridges.md#cartridge-slots)), DELETE FROM CARD (asks first) |
| A on UNMOUNT CARD | Unmount, so that the card can be taken out |
| B, or A on BACK | Back to the main menu |

A cartridge run from the card is read whole into PSRAM, checked like a
cartridge loaded from a slot (magic, ABI, CRC), and run from there. No slot
is written. It shows as slot `sd` in HELLO and `/api/runtime`. The setup
[default cartridge](../software/api.md#select-a-cartridge-slot) stays a
flash slot.

**COPY TO SLOT** writes the cartridge into the chosen flash slot in 4 KiB
pieces, with the same checks as an upload. It replaces what the slot held.

## The Store

On builds with a card slot, the slot chooser on a Store game's page goes past
the last slot (`cart31` on the ESP32-P4) to `To: MICROSD CARD`. The game is downloaded into memory, checked,
and only then written to `PRG32/CARTS/<game id>.prg32`. A failed download
leaves the card as it was. After it is installed, A runs it from the card.

## Writing Safely

- A cartridge is saved under a temporary name first, flushed, and then
  renamed, so a power cut leaves either the old file or the new one.
- `prg32_sd_close()` flushes the file and the FAT before it returns: a file is
  safe on the card once it is closed. Data written but not closed can be lost
  if the power goes or the card is taken out.
- A cartridge's open files are closed when another cartridge loads or the
  cartridge is unloaded.

## Configuration

`CONFIG_PRG32_SD_CARD` (menuconfig: `PRG32 Framework` -> `microSD card`)
builds the card support. It is on in every ESP32-P4 pin profile (`p4devkit1_ili9341`
and `p4devkit1_lt8912b`, the same socket and settings, which `tests/test_sd_card.py`
keeps alike; and `p4pc_olimex_hdmi`, whose socket's supply is switched by GPIO45,
active low, `CONFIG_PRG32_SD_POWER_GPIO`) and in no ESP32-C6 profile; the
slot, bus width, clock, GPIOs, LDO channel and an optional power-switch GPIO
are options of the same menu. The ESP32-P4 profile also builds FAT with long
file names (UTF-8) and file locking, with FAT's buffers in PSRAM.

Source: `components/prg32/prg32_sd.c` (mount, cartridges, ABI calls) and
`components/prg32/prg32_sd_names.c` (the name and folder rules, tested on the
host by `tests/test_sd_card.py`).

## Not Supported

- exFAT cards, and cards larger than FAT32 allows (2 TB).
- Formatting from PRG32.
- Card detect and write-protect switches: the DEV-KIT's table lists none.
- A card in the ESP32-C6 boards or QEMU.

## Related Documentation

- [microSD ABI](../software/abi.md#files-on-the-microsd-card)
- [Web API: microSD card](../software/api.md#microsd-card)
- [`p4devkit1_ili9341` profile](profiles/p4devkit1_ili9341.md), [`p4devkit1_lt8912b` profile](profiles/p4devkit1_lt8912b.md), [`p4pc_olimex_hdmi` profile](profiles/p4pc_olimex_hdmi.md)
- [ESP32-P4 support status](../usage/esp32p4.md#support-status)
- [PSRAM on the ESP32-P4](memory.md#psram-on-the-esp32-p4)
