# Firmware Releases

PRG32 publishes the resident firmware of the ESP32-C6 and, since `v1.9.0`,
the [ESP32-P4](esp32p4.md) as
[GitHub releases](https://github.com/riscv-prg32/PRG32/releases). Both are
built from the same source in one workflow run, and a release carries the
same cartridge ABI for both. A release can
be flashed without ESP-IDF and without the PRG32 SDK:

- from a terminal, with the stand-alone
  [`tools/prg32_flash_release.py`](../../tools/prg32_flash_release.py);
- from a browser, through the PRG32-Construction-Kit and the CartridgeStore
  (see [web flashing](#web-flashing-construction-kit-and-cartridgestore)).

Flashing a release writes only the bootloader, the partition table, and the
application. Wi-Fi settings, joystick calibration, the default cartridge, the
cartridge slots (eight; 32 on the ESP32-P4), scores, and cartridge saves stay
on the board.

## Flash a release from a terminal

You need Python 3.9 or newer and the board's connector labelled **USB**
(see the [setup notes](../../README.md#install--setup) for drivers and serial
permissions). Download
[`prg32_flash_release.py`](../../tools/prg32_flash_release.py), or take it from
the release's assets, and run it:

```bash
python3 prg32_flash_release.py
```

The tool lists the releases, asks for the [pin profile](../hardware/profiles/README.md)
that matches your wiring, downloads the three flash parts, checks each against
the SHA-256 in the manifest, finds the ESP32-C6 native USB port, and flashes.
The first time, it offers to install `esptool` (Espressif's flasher package from
PyPI, which brings `pyserial`) into its own environment at
`~/.prg32/flasher-venv`; nothing is installed into the system Python. Downloads
are cached in `~/.prg32/firmware-cache/<version>/`.

Without questions:

```bash
python3 prg32_flash_release.py --release v1.9.0 --profile breadboard1 --yes
```

### Profile names

Releases made after 2026-12-17 name each profile by its
[profile ID](profiles.md#profile-ids), such as `prg32_breadboard1_esp32c6devkit_ili9341_max98357a`, and
earlier releases by its former name, such as `breadboard1`. The flasher
accepts either name with either release: `--profile pcb1` finds
`prg32_pcb1_esp32c6devkit_ili9341_max98357a` in a new release, and the ID finds
`pcb1` in an old one (`PROFILE_NAME_GROUPS` in
[`tools/prg32_flash_release.py`](../../tools/prg32_flash_release.py)). A
flasher from a release before the IDs knows only the former names; use the
flasher of the release you flash.

Releases carry the ESP32-C6 profiles `prg32_breadboard1_esp32c6devkit_ili9341_max98357a`,
`prg32_breadboard2_esp32c6devkit_ili9341_max98357a`,
`prg32_pcb1_esp32c6devkit_ili9341_max98357a`, and
`prg32_pad_esp32c6devkit_ili9341_max98357a`, and the ESP32-P4 profiles
`waveshare_none_esp32p4devkit_ili9341_es8311` and `olimex_none_esp32p4pc_lt8912b_es8311`. The other
IDs (the `_uda1334a` profiles, the DEV-KIT's LT8912B profiles, and the
MAYpad32) are built by CI or by hand but not released until they are tried on
a board (`UNRELEASED_PROFILES` in `tests/test_firmware_release.py`).

### ESP32-P4 DEV-KIT

The ESP32-P4 (`waveshare_none_esp32p4devkit_ili9341_es8311`, named `p4devkit1` in releases up to
`v1.9.x` and `p4devkit1_ili9341` up to 2026-12-17; the flasher accepts any of them) is flashed through the DEV-KIT's USB-UART bridge
(WCH CH343), not a native USB port. The bridge cannot be told from other
serial devices, so give its port
([finding it](esp32p4.md#find-the-port-and-flash)):

```bash
python3 prg32_flash_release.py --release v1.9.0 --profile waveshare_none_esp32p4devkit_ili9341_es8311 --port /dev/cu.usbmodemXXXX
```

esptool resets the board into its ROM bootloader through the bridge by itself.
The ESP32-P4 partition table starts with the ESP32-C6 rows and adds 24 slots
after them, so `cart0` to `cart7`, scores and saves sit at the same offsets and
are kept. A board that ran other firmware before may hold anything there: flash
it the first time with `--erase-all`, which erases the whole 16 MB.

### Olimex ESP32-P4-PC

The Olimex ESP32-P4-PC (`olimex_none_esp32p4pc_lt8912b_es8311`, formerly `p4pc_olimex_hdmi`, in releases after `v1.9.x`) is
flashed through its USB-C connector, which is the ESP32-P4's own USB
Serial/JTAG port; esptool resets it into the ROM bootloader through that port.
Give the port, as for the DEV-KIT
([profile](../hardware/profiles/p4pc_olimex_hdmi.md)):

```bash
python3 prg32_flash_release.py --release <tag> --profile olimex_none_esp32p4pc_lt8912b_es8311 --port /dev/cu.usbmodemXXXX
```

It uses the same ESP32-P4 partition table and flash settings as the DEV-KIT.

| Option | Effect |
|---|---|
| `--list` | List the firmware releases, their ABI, and their profiles |
| `--release TAG` | Flash this release; `latest` is the newest non-pre-release |
| `--profile NAME` | A released [profile ID](#profile-names) or its former name: `breadboard1`, `breadboard2`, `pcb1`, `prg32-pad` (ESP32-C6), `p4devkit1_ili9341`, `p4pc_olimex_hdmi` (ESP32-P4) |
| `--port PORT` | Serial port: needed when several ESP32-C6 boards are connected, and always for the ESP32-P4 |
| `--manifest FILE_OR_URL` | Use a `prg32-firmware-1.1.json` or `prg32-firmware.json` from a folder or a mirror instead of GitHub (offline classrooms) |
| `--download-only` | Download and verify, do not flash |
| `--dry-run` | Print the `esptool` commands |
| `--erase-all` | Erase the whole flash first. **Deletes Wi-Fi settings, all cartridges, scores, and saves** |
| `--yes` | Answer yes to every question |

Set `GITHUB_TOKEN` if GitHub's limit of 60 anonymous API requests per hour is
reached, for example when a whole classroom shares one address.

> [!WARNING]
> `pcb1` (`prg32_pcb1_*`) wires the joystick DOWN switch to GPIO13, which is
> USB D+. After a `pcb1` firmware boots, the native USB port stops answering. Flashing it on
> breadboard hardware makes the board unreachable over USB until BOOT and RESET
> are pressed by hand. The tool asks for confirmation before flashing it.

If the screen stays dark after flashing, press RESET once: the chip can stay in
its ROM bootloader after the automatic reset.

## Release contents

Each release has, for a tag such as `v1.9.0`:

```text
prg32-firmware-1.1.json                                     manifest of every profile (format 1.1, below)
prg32-firmware.json                                         manifest of the ESP32-C6 profiles (format 1.0)
prg32-firmware-v1.9.0-<chip>-<profile>-bootloader.bin       written at 0x0 (ESP32-C6) or 0x2000 (ESP32-P4)
prg32-firmware-v1.9.0-<chip>-<profile>-partition-table.bin  written at 0x8000
prg32-firmware-v1.9.0-<chip>-<profile>-app.bin              written at 0x10000
prg32-firmware-v1.9.0-esp32p4-p4devkit1-dependencies.lock           the component versions the ESP32-P4 build resolved
prg32_flash_release.py                                      the stand-alone flasher
SHA256SUMS                                                  checksums of every file
```

with `<chip>-<profile>` one of `esp32c6-breadboard1`, `esp32c6-breadboard2`,
`esp32c6-pcb1`, `esp32c6-prg32-pad`, and `esp32p4-p4devkit1` (`esp32p4-p4devkit1_ili9341`
in releases after `v1.9.x`, together with `esp32p4-p4pc_olimex_hdmi`), or the
`<chip>-<profile ID>` of the [released profiles](#profile-names) in releases
after 2026-12-17. Releases up to
`v1.8.1` have only `prg32-firmware.json` and the ESP32-C6 parts of
`breadboard1`, `breadboard2`, and `pcb1`.

The ESP32-P4 partition table is the ESP32-C6 one with 24 more slots at the end; the bootloader offset also differs:

```text
flash offset   partition          written by a release
0x000000       bootloader         yes (ESP32-C6)
0x002000       bootloader         yes (ESP32-P4)
0x008000       partition table    yes
0x009000       nvs                no   (Wi-Fi, calibration, default cartridge)
0x00f000       phy_init           no
0x010000       factory app        yes
0x210000       cart0 ... cart7    no   (8 x 128 KiB cartridge slots)
0x310000       scores             no
0x330000       saves              no   (cartridge saves, docs/software/save_abi.md)
0x3b0000       cart8 ... cart31   no   (ESP32-P4 only: 24 more 128 KiB slots)
```

An ESP32-P4 release carries the 32-slot partition table
([cartridge slots](../software/cartridges.md#cartridge-slots)). Its first rows
are the eight-slot table's, so flashing it over an older P4 release keeps
`cart0` to `cart7`, scores and saves; `cart8` to `cart31` start empty, unless
the board held other firmware there (then flash once with `--erase-all`).

The parts are separate on purpose. A merged single image fills the gap from
0x9000 to 0xffff with 0xFF and so erases NVS; the
[legacy merged image](publishing_and_flashing_firmware.md) does that.

## Manifest format `prg32-firmware-release-1.0`

`prg32-firmware.json` describes the ESP32-C6 profiles of a release. Releases
up to `v1.8.1` have only this manifest, and since `v1.9.0` it is kept,
unchanged in format and listing only the ESP32-C6 profiles, for the hosts
written for it (older copies of the flasher and of the
[web flashers](#web-flashing-construction-kit-and-cartridgestore)). A host
that knows format 1.1 reads [`prg32-firmware-1.1.json`](#manifest-format-prg32-firmware-release-11)
instead when a release has it.

```json
{
  "format": "prg32-firmware-release-1.0",
  "name": "PRG32 resident firmware",
  "version": "v1.8.0",
  "commit": "<git commit>",
  "esp_idf": "v5.4.1",
  "chip": "esp32c6",
  "abi": { "major": 1, "minor": 17, "hash": "0xfe1f7da3" },
  "flash": { "flash_mode": "dio", "flash_size": "4MB", "flash_freq": "80m" },
  "preserves": ["nvs", "phy_init", "cart0", "...", "cart7", "scores", "saves", "cart8", "...", "cart31"],
  "profiles": [
    {
      "name": "breadboard1",
      "description": "First breadboard: 5-way digital joystick, buttons A, B, C, D",
      "parts": [
        { "role": "bootloader", "offset": "0x0", "file": "...", "size": 21984, "sha256": "..." },
        { "role": "partition-table", "offset": "0x8000", "file": "...", "size": 3072, "sha256": "..." },
        { "role": "app", "offset": "0x10000", "file": "...", "size": 1622352, "sha256": "..." }
      ]
    },
    { "name": "pcb1", "warning": "pcb1 uses GPIO13 (USB D+) ...", "parts": ["..."] }
  ]
}
```

Rules for hosts:

- Reject a `format` other than `prg32-firmware-release-1.0` and a `chip`
  other than `esp32c6`. A later incompatible format gets a new string.
- `file` names are relative to the manifest's own location.
- Verify each part's `sha256` before writing it, and write each part at its
  `offset` only. Never erase or write the partitions in `preserves` unless the
  user explicitly asks for a full erase.
- Show `description` when asking for a profile, and show `warning`, when
  present, before flashing.
- `abi` is the cartridge ABI the firmware exports
  ([ABI](../software/abi.md)); a host can use it to tell whether the user's
  cartridges will still run.

## Manifest format `prg32-firmware-release-1.1`

`prg32-firmware-1.1.json` (since `v1.9.0`) lists every profile of every chip.
It differs from 1.0 in three ways: the top-level `chip` and `flash` move into
each profile, a top-level `chips` lists the chips of the release, and a
profile may carry a `note`:

```json
{
  "format": "prg32-firmware-release-1.1",
  "name": "PRG32 resident firmware",
  "version": "v1.9.0",
  "commit": "<git commit>",
  "esp_idf": "v5.4.1",
  "chips": ["esp32c6", "esp32p4"],
  "abi": { "major": 1, "minor": 17, "hash": "0xfe1f7da3" },
  "preserves": ["nvs", "phy_init", "cart0", "...", "cart7", "scores", "saves", "cart8", "...", "cart31"],
  "profiles": [
    {
      "name": "breadboard1",
      "chip": "esp32c6",
      "flash": { "flash_mode": "dio", "flash_size": "4MB", "flash_freq": "80m" },
      "description": "First breadboard: 5-way digital joystick, buttons A, B, C, D",
      "parts": ["..."]
    },
    {
      "name": "p4devkit1_ili9341",
      "chip": "esp32p4",
      "flash": { "flash_mode": "dio", "flash_size": "16MB", "flash_freq": "80m" },
      "description": "ESP32-P4: Waveshare ESP32-P4-Module DEV-KIT, ...",
      "note": "Connect the DEV-KIT's USB-UART port and give it with --port. ...",
      "parts": [
        { "role": "bootloader", "offset": "0x2000", "file": "...", "size": 0, "sha256": "..." },
        { "role": "partition-table", "offset": "0x8000", "file": "...", "size": 0, "sha256": "..." },
        { "role": "app", "offset": "0x10000", "file": "...", "size": 0, "sha256": "..." }
      ]
    }
  ]
}
```

Rules for hosts, in addition to the 1.0 rules above:

- Reject a `format` other than the two above, and offer only the profiles
  whose `chip` the host can flash.
- Use each profile's own `chip` (esptool `--chip`) and `flash` settings.
- Check the chip the board reports against the profile's `chip` before
  writing; esptool does this by itself.
- Show `note`, when present, before flashing, without asking for
  confirmation (a `warning` still asks).
## Making a release

Releases are built by GitHub Actions, not on a developer's computer, so that
local settings such as `profiles/sdkconfig.defaults.local` never reach a
release. [`.github/workflows/release.yml`](../../.github/workflows/release.yml)
runs when a `v*` tag is pushed:

1. For each pin profile, in the `espressif/idf:v5.5.6` container, it builds
   with `profiles/sdkconfig.defaults;profiles/sdkconfig.defaults.<chip>;profiles/sdkconfig.pins.<profile>`
   (the same defaults as `python3 -m prg32 esp32c6 build -p <profile>` and
   `python3 -m prg32 esp32p4 build`): the [released profiles](#profile-names).
   Each firmware reports its profile ID in HELLO.
2. [`tools/prg32_firmware_release.py`](../../tools/prg32_firmware_release.py) `package`
   copies the three parts and fails if the firmware does not report exactly
   the tag as its version: a `-dirty` suffix means the build changed a tracked
   file. The ESP32-P4 build re-solves `dependencies.lock`, which git tracks for
   the ESP32-C6, so its job first tells git to ignore that file
   (`git update-index --assume-unchanged`) and upgrades the component manager
   to 2.4 ([build](esp32p4.md#build)); `package --dependencies-lock` then
   publishes the lock that build resolved.
3. `prg32_firmware_release.py manifest` writes `prg32-firmware-1.1.json`
   (every profile) and `prg32-firmware.json` (the ESP32-C6 profiles) and
   `SHA256SUMS`, and `gh release create` publishes them with the flasher.

To release, tag the commit on `main` and push the tag:

```bash
git tag -a v1.9.0 -m "PRG32 firmware v1.9.0"
git push origin v1.9.0
```

The version is taken from `git describe --tags`, so tag before building.
Running the workflow by hand (`workflow_dispatch`) builds the same files as an
artifact without publishing a release.

## Web flashing: Construction Kit and CartridgeStore

The PRG32-Construction-Kit and the CartridgeStore offer the same browsing,
selection, download, and flashing in the browser, using Web Serial and
Espressif's `esptool-js`. They follow the manifest rules above. Since
2026-12-07 both read `prg32-firmware-1.1.json` when a release has it, and
`prg32-firmware.json` otherwise, so they offer every profile of `v1.9.0` and
later, `p4devkit1` (renamed `p4devkit1_ili9341` after `v1.9.x`) included, and the ESP32-C6 profiles of earlier releases.
Because GitHub's download servers do not allow browser pages on other sites to
read release files, both servers fetch and cache the manifest and the parts
and serve them from their own origin. Their status, and which branch carries
the format 1.1 change, is tracked in
[Web-to-USB deployment](../software/web_usb_deployment.md#firmware-flashing).

## Validation record

- 2026-11-07: `tests/test_firmware_release.py` checks packaging, the manifest,
  checksums, the offsets never touching NVS, and the flasher's selection and
  command line without network or board. The flasher's dry run from a local
  manifest was checked with no ESP-IDF or PRG32 SDK on the `PATH`.
- 2026-11-07: release `v1.8.0` built by the workflow for all three profiles
  (each reported exactly `v1.8.0`). In a clean environment (`env -i`, a fresh
  `HOME`, `PATH=/usr/bin:/bin`, Apple's Python 3.9), the flasher downloaded from
  the release itself listed `v1.8.0`, installed esptool into its private
  environment, downloaded and verified the `breadboard1` parts, and flashed the
  attached breadboard1 ESP32-C6. esptool erased only 0x0-0x5fff, 0x8000-0x8fff
  and 0x10000-0x19dfff; HELLO then reported firmware `v1.8.0`. No cartridge slot
  was written or erased.
- 2026-11-15: release `v1.8.1` built by the workflow for all three profiles. The
  `breadboard1` parts, downloaded from the release and checked against
  `SHA256SUMS`, were flashed on the attached breadboard1 ESP32-C6 with
  `prg32_flash_release.py --manifest` (a local copy, because the host Python
  could not verify GitHub's certificate). esptool erased only 0x0-0x5fff,
  0x8000-0x8fff and 0x10000-0x19efff; HELLO then reported firmware `v1.8.1`,
  ABI 1.8, and 8 slots. No cartridge slot was written or erased. The `v1.8.1`
  manifest still describes `breadboard1` as having "buttons A and B"; the
  description in `tools/prg32_firmware_release.py` now lists A, B, C, D and
  applies from the next release.
- 2026-12-07: format 1.1 and the ESP32-P4 and `prg32-pad` release builds.
  `tests/test_firmware_release.py` checks both manifests, the ESP32-P4
  bootloader offset and flash size, the published lock, that the 1.0 manifest
  never lists an ESP32-P4 profile, the flasher's chip and flash settings per
  profile, and that it asks for the ESP32-P4 port. The `p4devkit1` and
  `prg32-pad` builds were run as the workflow runs them in a clean worktree
  ([evidence](../../evidence/release-p4-2026-12-07/checks.txt)). No release
  was published and no board was flashed.
- 2026-12-15: the release workflow builds `p4pc_olimex_hdmi` too, with its
  description and flashing note in `tools/prg32_firmware_release.py`, and CI
  builds it in the ESP32-P4 job. `tests/test_firmware_release.py` checks that
  every profile of the release matrix has a description and that the matrix
  lists every supported profile. No release was published.
- 2026-12-17: the release workflow builds the six released profiles under
  their [profile IDs](#profile-names), and the flasher finds a profile by its
  ID or a former name in old and new manifests (`tests/test_firmware_release.py`,
  unit tests only). No release was published, and no web flasher was changed
  ([follow-ups](../software/web_usb_deployment.md#firmware-flashing)).
- 2026-12-26: release `v1.9.4`, built by the workflow for the six released
  profiles. Its `pcb1` files were flashed on an ESP32-C6 with
  `prg32_flash_release.py`; the board then reported `v1.9.4` and kept its
  cartridges. The two released ESP32-P4 firmwares were not run on a board: the
  attached DEV-KIT, wired for HDMI, got a build of the tag for its own profile
  ([record](../../evidence/store-v1.9.4-2026-12-26/checks.txt)).
- 2026-12-26: release `v1.9.5` (ABI 1.22), built by the workflow for the six
  released profiles. Every downloaded file matched `SHA256SUMS` and the
  manifests. None of the six was run on a board: the attached DEV-KIT, wired
  for HDMI, got a build of the tag for its own profile
  ([record](../../evidence/cart-icon-2026-12-26/release.txt)).
- 2026-12-26: release `v1.9.6` (ABI 1.22), built by the workflow for the six
  released profiles: the ESP32-P4's [optimized render loops](../software/audio_engine.md)
  and the HDMI display's name in performance results. Every downloaded file
  matched `SHA256SUMS` and the manifests. The `pcb1` files were flashed on an
  ESP32-C6 with `prg32_flash_release.py`; the board then reported `v1.9.6` and
  kept its cartridges and saves. The other five were not run on a board: the
  attached DEV-KIT, wired for HDMI, got a build of the tag for its own profile
  ([record](../../evidence/release-v1.9.6-2026-12-26/release.txt)).
