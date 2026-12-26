# PRG32 Cartridges

PRG32 Cartridges allow users to try new games or tools without reflashing the
whole firmware. The base package format remains readable across firmware
versions, while executable ABI compatibility follows the rules in
[the ABI guide](abi.md). Audio assets are stored in an optional trailing AUDIO
block, and store metadata can be appended after the legacy payload as a
`PRG32META` trailer.

The in-tree cartridges under [`cartridges/`](../../cartridges/README.md) are
built as portable packages. Bach's host syntax check uses the public PRG32
headers directly, so its button masks and audio-mode constants match firmware.
Other cartridge host checks that use small API test headers must keep those
declarations in sync with the public headers.

## Architecture and Format

```text
PRG32 firmware
|-- display, input, audio, score, multiplayer APIs
|-- cartridge loader
|-- executable cartridge RAM
|-- cart0 flash partition
|-- cart1 flash partition
|-- cart2 flash partition
|-- cart3 flash partition
|-- cart4 flash partition
|-- cart5 flash partition
|-- cart6 flash partition
|-- cart7 flash partition
`-- cart8 ... cart31 flash partitions (ESP32-P4 only)

game.prg32
|-- PRG2 cartridge header
|-- linked RV32 code/data payload
|-- optional AUD0 audio block
`-- optional PRG32META metadata trailer
```

The firmware exports the PRG32 API addresses and the cartridge RAM address. `python3 -m prg32` links a game against those addresses and creates a `.prg32` package. The firmware validates the package, persists it in the chosen slot, loads any optional AUDIO block, copies code into executable cartridge RAM, and calls `<game>_init`, `<game>_update`, and `<game>_draw`.

When starting a stored cartridge, the firmware reads only its header, code/data
payload, and optional AUDIO block into temporary RAM. Store metadata and artwork
remain in flash. A Store-ready package can therefore have a large screenshot or
icon without making the cartridge itself more expensive to start.

### Flash Layout & Slots

<a id="cartridge-slots"></a>
`profiles/partitions_prg32.csv` is used by the ESP32-C6 and QEMU builds:

```text
factory: resident PRG32 firmware
cart0:   uploaded cartridge slot 0
cart1:   uploaded cartridge slot 1
cart2:   uploaded cartridge slot 2
cart3:   uploaded cartridge slot 3
cart4:   uploaded cartridge slot 4
cart5:   uploaded cartridge slot 5
cart6:   uploaded cartridge slot 6
cart7:   uploaded cartridge slot 7
scores:  persistent local scoreboard storage
saves:   cartridge saves (docs/software/save_abi.md)

ESP32-P4 only (profiles/partitions_prg32_p4.csv), after the rows above:
cart8 ... cart31: 24 more uploaded cartridge slots
```

The checked-in classroom firmware supports eight persistent slots (`cart0` to
`cart7`) on the ESP32-C6 and QEMU, whose flash is 4 MB.

The ESP32-P4 has 16 MB of flash and 32 slots, `cart0` to `cart31`
(2026-12-15, [evidence](../../evidence/p4-32-slots-2026-12-15/checks.txt)).
Its table, `profiles/partitions_prg32_p4.csv`, starts with every row of the
ESP32-C6 table, so `cart0` to `cart7`, `scores` and `saves` keep their
offsets and flashing the new firmware keeps their contents. `cart8` to
`cart31` follow the saves, from 0x3b0000 to 0x6b0000:

| Slots | Partition subtypes | Offsets |
|---|---|---|
| `cart0`–`cart7` | 0x40–0x47 | 0x210000–0x2f0000, as on the ESP32-C6 |
| `cart8`–`cart15` | 0x48–0x4f | 0x3b0000–0x490000 |
| `cart16`–`cart31` | 0x60–0x6f (0x50 is `saves`) | 0x4b0000–0x690000 |

The count is the Kconfig option `CONFIG_PRG32_CART_SLOT_COUNT` (8 by default,
32 when the target is the ESP32-P4, set in `profiles/sdkconfig.defaults.esp32p4`
with the table). Hosts read it from the `slots` field of
[HELLO](usb_protocol.md#hello-response); `python3 -m prg32 esp32p4 upload` checks a
`--slot` against the P4 table. The setup lists of stored cartridges scroll
when they have more rows than fit on the screen.

Each 128 KiB partition stores a `.prg32` package up to the configured
128 KiB default. Only one cartridge is loaded into executable RAM at a time, so
additional slots cost flash space, not runtime RAM. Starting a stored
cartridge copies its code/data straight from flash into executable RAM, with
no heap copy of the package; see
[Maximizing free heap](../hardware/memory.md#maximizing-free-heap).

After reset, one stored cartridge starts automatically. When multiple slots contain games, PRG32 enters setup unless a default cartridge has been saved. Use `DEFAULT CARTRIDGE` in setup to choose the slot that should boot automatically, or `RUN CARTRIDGE` to inspect slots. Erasing the default slot also clears the saved default.

## Building and Uploading

When you have a running PRG32 configuration, you have multiple options to run your first cartridge:
- Setup the [Cartridge Store](/docs/cartridge_store/cartridge_store.md) and download one of the available cartridges.
- Download or create your own cartridge and upload it via the host tooling.

The PRG32 repository comes with many example cartridge source codes. Here is an example of how to build and upload the cartridge of the game "Asteroids".

### 1. Build a Portable Cartridge
New `.prg32` cartridges use the portable ABI table and do not depend on a particular firmware ELF. Build an example after loading the ESP-IDF environment:

Portable ABI-table output is mandatory for new builds. The builder rejects
firmware-specific inputs (`--firmware-elf`, `--runtime-url`, and
`--legacy-absolute-imports`). Existing legacy packages can still load if they
match their resident firmware; see [the ABI guide](abi.md).

```bash
python3 -m prg32 cartridge build \
  examples/games/asteroids/graphics/game.S \
  --portable \
  --entry-prefix asteroids_graphics \
  --name asteroids \
  --out build-esp32c6/asteroids.prg32
```

The builder rejects firmware-specific absolute-import builds (`--firmware-elf`, `--runtime-url`, and `--legacy-absolute-imports`). Existing cartridges of that kind remain loadable only with matching resident firmware.
See [the ABI guide](abi.md) for compatibility.

A cartridge can also be written in PRG32 Python. `python3 -m prg32 python
build` translates `game.py` into C (or assembly with `--asm`), writes it beside
the cartridge, and builds it with this same builder:

```bash
python3 -m prg32 python build \
  examples/games/pong/python/game.py \
  --entry-prefix pong_python \
  --name pong-python \
  --out build-esp32c6/pong-python.prg32
```

See [PRG32 Python](python_language.md) for the language and its options.

### 2. Upload to Board (ESP32-C6)
Upload it to the physical board over Wi-Fi:

```bash
python3 -m prg32 esp32c6 upload build-esp32c6/asteroids.prg32 --url http://192.168.4.1
```

The firmware stores the cartridge in `cart0` by default and starts running it from the main loop. You can upload to another slot with `--slot cart1`.

When Wi-Fi is unavailable, connect the board's connector labelled USB and
upload through the running firmware's automatically detected USB protocol:

```bash
python3 -m prg32 esp32c6 upload build-esp32c6/asteroids.prg32 --slot cart0
```

Without `--url` or `--port`, the SDK finds the board by its native USB ID and
prints the port it chose. With several boards connected, pass the port name for
your host, for example `--port COM5` (Windows), `--port /dev/ttyACM0` (Linux),
or `--port /dev/cu.usbmodem101` (macOS); `python3 -m prg32 esp32c6 ports` lists
them ([tooling](../usage/tooling.md#upload--run-cartridges)).
USB upload validates the portable ABI and RAM requirement, opens the device's
progress screen, streams into the selected slot, prints progress every 10%,
and reports success or failure. A 24 KiB cartridge takes about two seconds.
No reset, bootloader entry, upload mode, or network is required. Add
`--command run`, `--command performance`, or (on PRG32-Qt) `--command debug`.
The complete wire contract is in the [device protocol](usb_protocol.md); web
applications use the same protocol through
[Web-to-USB cartridge deployment](web_usb_deployment.md).

### 3. Upload to Emulator (QEMU)
For a stopped QEMU instance, stage directly into its flash image:

```bash
python3 -m prg32 qemu upload build-esp32c6/asteroids.prg32
```

Then start QEMU:
```bash
python3 -m qemu run
```

For a running QEMU instance, use the same live protocol as hardware:

```bash
python3 -m prg32 esp32c6 upload game.prg32 \
  --port socket://127.0.0.1:5555 --command run
```

## Binary Format

### Base Header

The `.prg32` header starts with magic `PRG2` and stores:

- ABI major and minor version
- header size
- flags
- cartridge load address
- code size
- memory size
- init/update/draw offsets
- code payload CRC32
- cartridge name

Current executable cartridge ABI version: major `1`, minor `1`.

`PRG32_CART_FLAG_AUDIO_BLOCK` marks a cartridge that has a trailing AUDIO block.
`PRG32_CART_FLAG_MULTIPLAYER` marks a cartridge that intentionally uses the multiplayer service. 

### Payload

The code payload is linked for `prg32_cart_exec`, copied into executable RAM, and called by the resident firmware. 

#### Assembly

The existing graphics examples already follow the right shape:
- export `<name>_init`, `<name>_update`, and `<name>_draw`
- use normal RV32 calling convention
- save `ra` before calling PRG32 C helpers
- keep stack alignment at 16 bytes around C calls
- keep code/data small enough for the configured cartridge RAM profile

The cartridge linker resolves normal calls such as `call prg32_gfx_clear`.

#### C

C examples use the same entry shape and the same PRG32 ABI:

```c
void platformer_c_init(void);
void platformer_c_update(void);
void platformer_c_draw(void);
```

Build them with the same tool. The builder detects `.c` sources and compiles them as small freestanding C modules. Keep C cartridges small and avoid standard-library calls. Use the helpers in `prg32.h` for display, input, audio, sprites, playfields, and platform physics.

### Optional AUDIO Block

When present, the AUDIO block follows immediately after the code payload:

```text
PRG2 header
code/data payload
AUD0 audio block
```

The firmware loads the AUDIO block before calling `<game>_init`, so a cartridge can immediately call `prg32_audio_play_sample(0, 255, 1024)` when sample `0` is defined in the block. Cartridges without AUDIO blocks remain valid. AUDIO blocks are stored after the code payload and count against cartridge package size and partition size, not cartridge executable RAM.

The AUDIO block header stores offsets to:
- sample descriptors
- instrument descriptors
- track descriptors
- tracker events
- raw sample bytes

The firmware (`prg32_audio_load_block` in
`components/prg32_audio/audio_assets.c`) refuses to load a block whose tables
or sample ranges fall outside `block_size`. Tracker events occupy the bytes
from `events_offset` up to `data_offset`, so `events_offset` must not exceed
`data_offset`; each track's `event_offset` and `event_count` must stay inside
that section. A refused block stops the cartridge from loading with "failed to
load cartridge AUDIO block". `tools/prg32audio_pack.py` always writes the
sections in this order. `tests/test_prg32_audio_block.py` compiles the parser
on the host and checks these rules.

#### Sample Descriptor

```c
typedef struct {
    uint32_t offset;
    uint32_t length;
    uint32_t loop_start;
    uint32_t loop_end;
    uint16_t base_note;
    uint8_t flags;
    uint8_t reserved;
} prg32_sample_desc_t;
```

Flag bit 0 enables looping. Source sample bytes are unsigned 8-bit PCM mono,
unless flag bit 1 (`PRG32_AUDIO_SAMPLE_PCM16`) marks signed 16-bit
little-endian data: two bytes per sample, with `length` and the loop points
still counting samples. Flag bit 2 (`PRG32_AUDIO_SAMPLE_INTERPOLATE`) plays
the sample with linear interpolation. A cartridge with a 16-bit sample
requires the `audio_pcm16` feature; see
[16-bit samples](../tools/audio.md#16-bit-samples). A sample of more than 65535
samples requires the `audio_long_samples` feature; see
[long samples](../tools/audio.md#long-samples).

#### Instrument Descriptor

```c
typedef struct {
    uint16_t sample_id;
    uint8_t default_volume;
    int8_t default_pan;
    uint8_t attack;
    uint8_t decay;
    uint8_t sustain;
    uint8_t release;
} prg32_instrument_desc_t;
```

For ordinary sample IDs, instruments retain the original PCM behavior. Sample
IDs with bit 15 set select ABI-neutral SID-like procedural instruments; their
ADSR bytes control the generated voice envelope. See
[`docs/tools/audio.md`](../tools/audio.md#sid-like-procedural-instruments) for
the encoding and synthesis behavior. The descriptor remains eight bytes.

#### Track Events

```c
typedef struct {
    uint8_t delta_ticks;
    uint8_t command;
    uint8_t arg0;
    uint8_t arg1;
} prg32_audio_event_t;
```

Commands include `NOTE_ON`, `NOTE_OFF`, `SET_VOLUME`, `SET_PAN`, `SET_TEMPO`, `PLAY_SAMPLE`, `JUMP`, and `END`.

#### Asset Packing Pipeline

```bash
python3 tools/wav2prg32sample.py input.wav --rate 22050 --out build/input.raw
python3 tools/prg32audio_pack.py audio.json --out build/audio.block
python3 -m prg32 cartridge build game.S \
  --portable \
  --entry-prefix mygame \
  --audio-block build/audio.block \
  --out build-esp32c6/mygame.prg32
```

### Optional Metadata Trailer

Store-ready cartridges append a TLV metadata trailer after the legacy payload (and optional audio block). All integer fields are little endian.

```text
legacy payload:
  PRG2 header
  linked code/data bytes
  optional AUD0 audio block

metadata trailer:
  magic[9]      = "PRG32META"
  version       = uint8, currently 1
  entry_count   = uint16
  trailer_size  = uint32, including this header and every TLV entry

entries:
  type[4]       = ASCII block type
  length        = uint32
  value[length] = raw block bytes
```

Known TLV block types:

| Type | Meaning |
| --- | --- |
| `META` | UTF-8 JSON metadata conforming to `prg32-metadata-1.0` |
| `ICON` | icon image bytes, preferably PNG; other cartridges can [read it](abi.md#icons-of-stored-cartridges) |
| `SCRN` | optional screenshot bytes, preferably PNG or JPEG |
| `SIGN` | optional signature bytes or UTF-8 JSON signature object |
| `COLO` | UTF-8 JSON colophon conforming to `prg32-colophon-1.0` |

Unknown block types are allowed and must be preserved by tools that rewrite a trailer. Malformed trailers fail safely: parsers validate the header length, entry count, and every block length before exposing decoded blocks.

Old firmware and tooling read only the legacy sizes from the `PRG2` header and ignore trailing bytes. PRG32 firmware recognizes the metadata trailer length when reading stored slots, so monolithic images stay intact across reset even though the game code loader ignores metadata bytes.

#### Metadata ABI

The `META` block uses ABI `prg32-metadata-1.0`.

```json
{
  "abi": "prg32-metadata-1.0",
  "id": "org.example.game",
  "title": "Game title",
  "version": "1.0.0",
  "summary": "Short description",
  "description": "Longer description",
  "authors": [
    {
      "name": "Author name",
      "email": "optional@example.com",
      "url": "https://optional.example"
    }
  ],
  "license": "MIT",
  "homepage": "https://example.org",
  "repository": "https://github.com/example/game",
  "tags": ["arcade", "riscv", "education"],
  "created_at": "2026-05-29T00:00:00Z",
  "updated_at": "2026-05-29T00:00:00Z",
  "runtime": {
    "platform": "PRG32",
    "isa": "RV32I",
    "architecture": "esp32c6",
    "architectures": [
      {
        "id": "esp32c6",
        "label": "ESP32-C6 hardware",
        "target": "esp32c6",
        "display": "ili9341",
        "isa": "RV32I"
      },
      {
        "id": "qemu",
        "label": "QEMU virtual screen",
        "target": "esp32c3",
        "display": "qemu-rgb",
        "isa": "RV32I"
      }
    ],
    "min_firmware": "optional"
  },
  "assets": {
    "icon": {
      "block": "ICON",
      "mime": "image/png"
    },
    "screenshot": {
      "block": "SCRN",
      "mime": "image/png",
      "optional": true
    }
  },
  "signature": {
    "block": "SIGN",
    "optional": true
  },
  "colophon": {
    "block": "COLO",
    "abi": "prg32-colophon-1.0"
  }
}
```

Required metadata fields are `abi`, `id`, `title`, and `version`. `authors` and `tags` must be arrays when present. Unknown fields are allowed for forward compatibility. The builder serializes JSON blocks deterministically with sorted keys and compact separators. Cartridges without `SCRN` or `SIGN` are valid. Cartridges without `COLO` are also valid, but the builder warns because the Cartridge Store prefers colophon-complete cartridges. See [colophon_abi.md](colophon_abi.md) for the colophon ABI documentation.

#### Architecture Variants

A `.prg32` file contains one linked executable image. ESP32-C6 hardware and the QEMU graphics workflow can use different target metadata or assets, so the Cartridge Store manages them as separate architecture variants of the same game/version:

| Architecture id | Build target | Typical output |
| --- | --- | --- |
| `esp32c6` | physical ESP32-C6 firmware | `build-esp32c6/game.prg32` |
| `qemu` | ESP32-C3 QEMU graphics firmware | `build-qemu/game.prg32` |

Build each variant as a portable cartridge, then attach metadata with the matching `--architecture`.

```bash
python3 -m prg32 store attach-metadata \
  build-esp32c6/game.prg32 \
  --metadata metadata.json \
  --icon icon.png \
  --screenshot screenshot.png \
  --colophon colophon.json \
  --architecture esp32c6 \
  --out dist/game-esp32c6.prg32

python3 -m prg32 store attach-metadata \
  build-qemu/game.prg32 \
  --metadata metadata.json \
  --icon icon.png \
  --colophon colophon.json \
  --architecture qemu \
  --out dist/game-qemu.prg32
```

## Inspecting Cartridges

You can inspect a built cartridge via:

```bash
python3 -m prg32 cartridge summary CARTRIDGE
```

The summary shows ABI major/minor, ABI hash, import model, and required or
optional feature bits. The runtime, Store download path, QEMU staging path,
and HTTP upload tool accept the compatible historical portable hashes listed
in [the ABI guide](abi.md). They reject other ABI hash mismatches, missing
required features, and incompatible legacy cartridges with a diagnostic message.

To verify a monolithic cartridge (including metadata):

```bash
python3 -m prg32 store inspect-metadata dist/game-esp32c6.prg32
```

## In-tree Store-ready Cartridges

The `cartridges/` directory contains complete portable examples with source,
metadata, screenshots, tests, and reproducible package scripts:

- [`blackjack`](../../cartridges/blackjack/README.md) demonstrates a complete
  game, host-tested rules, multiplayer presence, indexed graphics, and an AUD0
  soundtrack.
- [`devicedemo`](../../cartridges/devicedemo/README.md) is a safe smoke test for
  cartridge-visible graphics, input, audio, diagnostics, WiFi, and score APIs.
- [`bachdemo`](../../cartridges/bachdemo/README.md) exercises all eight audio
  voices, procedural waveforms, filtering, envelopes, and stereo panning.
- [`poing`](../../cartridges/poing/README.md) stress-tests public drawing calls
  with a real-time procedural sphere and perspective grid.

The build scripts use `python3 -m prg32 cartridge build` followed by the
`store` subcommands for metadata attachment. Every cartridge has a PNG
screenshot and a downloadable 30-second MP4 captured from the cartridge's
actual QEMU playfield and UART PCM audio:

| Cartridge | Screenshot | MP4 preview |
| --- | --- | --- |
| Bach Stereo Showcase | [PNG](../../cartridges/bachdemo/assets/screenshot.png) | [Download MP4](../../cartridges/bachdemo/assets/preview.mp4) |
| Blackjack | [PNG](../../cartridges/blackjack/screenshot.png) | [Download MP4](../../cartridges/blackjack/preview.mp4) |
| DeviceDemo+ | [PNG](../../cartridges/devicedemo/assets/screenshot.png) | [Download MP4](../../cartridges/devicedemo/assets/preview.mp4) |
| Poing | [PNG](../../cartridges/poing/assets/screenshot.png) | [Download MP4](../../cartridges/poing/assets/preview.mp4) |

On macOS, regenerate the previews after sourcing ESP-IDF, building the QEMU
firmware and all QEMU cartridge packages, and installing `imageio-ffmpeg`:

```bash
source "$HOME/esp-idf/export.sh"
python3 tools/capture_cartridge_previews.py
```

The recorder stages each cartridge into an isolated flash copy, runs it in
Espressif QEMU, continuously captures 30 seconds from the 320×200 SDL playfield, records the
firmware's 22050 Hz UART PCM stream, and sends scripted controls for visible
gameplay. Poing uses its compact QEMU core image during capture because its
catalog artwork and metadata are irrelevant to execution and can exhaust the
emulator firmware's transient loading heap. The deterministic validator used
by CI has no third-party dependencies:

```bash
python3 tools/validate_cartridge_media.py SCREENSHOT.png PREVIEW.mp4
```

### Continuous integration and delivery artifacts

GitHub Actions runs the same scripts for pull requests and for pushes to
`main` and `development`. The cartridge job covers all six in-tree
cartridges: it runs available host/source checks, validates the four cartridges'
screenshots and audiovisual previews, builds portable packages for `esp32c6`
and `qemu`, inspects metadata where present, and
checks the available bundle ZIPs and checksum manifests.
The separate host job installs its explicit `pytest` dependency before running
the repository smoke suite and generated-ABI check.
Two firmware jobs build the resident runtime for both targets: the physical
ESP32-C6 firmware and the ESP32-C3 QEMU firmware (`python3 -m prg32 qemu build`),
so a change that compiles for only one target is caught before merging.

The QEMU job builds the firmware but does not boot it. The boot check is the
QEMU smoke test in `python3 -m prg32 test` ([tooling](../usage/tooling.md#diagnostic-tasks)),
which opens an SDL window because the virtual display blocks the firmware
without one. A headless Linux machine, such as a CI runner or the
`espressif/idf` container, has no display for that window: run the test under
a virtual X server with `xvfb-run`. It also needs the ESP-IDF QEMU build and
the libraries it loads:

```bash
apt-get install -y xvfb libgcrypt20 libglib2.0-0 libpixman-1-0 libsdl2-2.0-0 libslirp0
python3 "$IDF_PATH/tools/idf_tools.py" install qemu-riscv32
. "$IDF_PATH/export.sh"
xvfb-run -a python3 -m prg32 test
```

`-a` picks a free display number. The smoke test also needs port 5555 free.
This recipe is not yet part of the workflow and has not been run on a CI
runner; it was checked only on macOS with a desktop session (2026-10-30).

Successful runs retain six downloadable workflow artifacts for 14 days:

- `blackjack-cartridge-package`, containing both `.prg32` variants and the
  versioned Cartridge Store bundle.
- `devicedemo-cartridge-package`, containing both `.prg32` variants and the
  Cartridge Store bundle.
- `bachdemo-cartridge-package`, containing both `.prg32` variants plus its
  screenshot and audiovisual preview.
- `poing-cartridge-package`, containing both `.prg32` variants plus its
  screenshot and audiovisual preview.
- `audiotest-cartridge-package`, containing source-only Audio Pan Test builds
  for both architectures.
- `performancetest-cartridge-package`, containing Performance Test builds for
  both architectures.

These are unsigned build artifacts. Publishing them to a Cartridge Store
remains an explicit authenticated release action.

## Multiplayer Cartridges

A cartridge opts in to multiplayer by calling `prg32_multiplayer_join(signature, flags)` from its game code. The build tool can also mark the package header with `PRG32_CART_FLAG_MULTIPLAYER`:

```bash
python3 -m prg32 cartridge build \
  examples/games/pong/c/game.c \
  --portable \
  --entry-prefix pong_c \
  --multiplayer \
  --name pong-mp \
  --out build-esp32c6/pong-mp.prg32
```

Use the same signature string for compatible cartridge builds. The WebSocket server groups only matching signatures, so a `pong-v1` cartridge never receives state from a `breakout-v1` cartridge or an incompatible `pong-v2` revision.

On ESP32-C6, multiplayer uses Wi-Fi station mode and the standalone Node.js [MultiplayerServer](https://github.com/riscv-prg32/MultiplayerServer). QEMU keeps the same API available with a local offline stub so the cartridge still builds and runs on the desktop path.

## Limits & Profiles

This is intentionally a classroom loader, not a general dynamic linker.

- Cartridge package size is 128 KiB.
- For details on executable Cartridge RAM limits and expanding the cartridge limits using profiles, see the [PRG32 Profiles](/docs/usage/profiles.md) documentation.
- `cartridge build` and `qemu upload` check executable RAM against the 128 KiB
  default profile. Pass `--cart-ram-kib 64` for the extended profile or
  `--cart-ram-kib 32` for the classroom profile. Portable cartridges built for a
  smaller profile run on the default one without being rebuilt;
  see [Matching Host Tools to the Profile](/docs/usage/profiles.md#matching-host-tools-to-the-profile).

## Development Guide

> [!IMPORTANT]
> This information is only intended for developers of the PRG32 framework.

### Cartridge Runtime Details

- Uploadable cartridges run from `prg32_cart_exec`. Portable cartridges use
  position-tolerant code and the ABI table; they need rebuilding only when
  their ABI requirements are no longer met, as described in
  [the ABI guide](abi.md).
  This execution buffer is explicitly placed in the `.iram1.data` section with
  16-byte alignment (`__attribute__((aligned(16)))`) so the RISC-V CPU can fetch
  cartridge instructions from high-speed internal RAM (IRAM).
- Keep `PRG32_CART_RAM_SIZE` small enough for classroom examples unless the
  partition/RAM plan is intentionally revised.
- When changing the default `PRG32_CART_RAM_PROFILE` in Kconfig or the
  `sdkconfig.defaults*` files, update `DEFAULT_CART_RAM_KIB` in
  `prg32/utilities/env_variables.py` so host-side checks match the firmware.
- Keep `profiles/partitions_prg32.csv`, `profiles/partitions_prg32_p4.csv`,
  `CONFIG_PRG32_CART_SLOT_COUNT`, `sdkconfig.defaults`, `sdkconfig.defaults.qemu`,
  and `sdkconfig.defaults.esp32p4` in sync when changing cartridge slots, and
  extend the name and subtype tables in `prg32_storage.c` and `prg32_cart.c`
  (`PRG32_CART_SLOT_COUNT_MAX`) past 32.
