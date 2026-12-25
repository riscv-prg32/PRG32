# Cartridge Store Integration

The PRG32 environment provides an open source server called the **Cartridge Store**. 

- Cartridge Store is the companion catalog service for PRG32 cartridges. It publishes architecture-specific `.prg32` artifacts for physical ESP32-C6 boards and QEMU desktop builds.
- It also provides Multiplayer and Score uploading.

Its standalone repository is [riscv-prg32/CartridgeStore](https://github.com/riscv-prg32/CartridgeStore).

The on-device browser reads catalog JSON through a bounded 8,192-byte sliding
window. It retains parsed result entries rather than allocating a full catalog
body; entries larger than the window are rejected, as are truncated catalogs. See
[Memory Architecture](../hardware/memory.md) for RAM measurement guidance.

This document records the firmware-side integration contract, including the
setup-mode catalog browser and downloader, cartridge metadata, and host tooling.

<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1200 620" width="100%" height="100%" style="background-color: #f8f9fa;font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Roboto, Helvetica, Arial, sans-serif;">
  <defs>
<!--Core Material Drop Shadow-->
    <filter id="shadow" x="-5%" y="-5%" width="110%" height="110%">
      <feDropShadow dx="0" dy="4" stdDeviation="6" flood-opacity="0.1" flood-color="#000"/>
    </filter>
<!--Primary Arrowhead (Indigo)-->
    <marker id="arrowPrimary" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
      <path d="M 0 0 L 10 5 L 0 10 z" fill="#3f51b5"/>
    </marker>
<!--Secondary Arrowhead (Gray)-->
    <marker id="arrowSecondary" viewBox="0 0 10 10" refX="8" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
      <path d="M 0 0 L 14 5 L 0 10 z" fill="#9e9e9e"/>
    </marker>
<!--Clip Path for Cartridge Store Header-->
    <clipPath id="storeClip">
      <rect x="400" y="60" width="280" height="480" rx="12"/>
    </clipPath>
  </defs>
<!--================= CONNECTORS (PATHS) =================-->
<!--Dev to Store-->
  <path d="M 320 155 L 390 155" fill="none" stroke="#3f51b5" stroke-width="2.5" marker-end="url(#arrowPrimary)"/>
<!--Catalog to Consumers (Right Side Flows)-->
<!--1. Catalog to Browse-->
  <path d="M 660 370 L 710 370 Q 720 370 720 360 L 720 330 Q 720 320 730 320 L 935 320" fill="none" stroke="#3f51b5" stroke-width="2.5" stroke-linejoin="round" marker-end="url(#arrowPrimary)"/>
<!--2. Catalog to Device Download-->
  <path d="M 660 420 L 935 420" fill="none" stroke="#3f51b5" stroke-width="2.5" marker-end="url(#arrowPrimary)"/>
<!--3. Catalog to Dev Download-->
  <path d="M 660 470 L 710 470 Q 720 470 720 480 L 720 510 Q 720 520 730 520 L 935 520" fill="none" stroke="#3f51b5" stroke-width="2.5" stroke-linejoin="round" marker-end="url(#arrowPrimary)"/>
<!--================= DEVELOPER MACHINE (PUBLISHER) =================-->
  <g transform="translate(0, 0)">
<!--Base Card-->
    <rect x="30" y="110" width="300" height="90" rx="12" fill="#ffffff" filter="url(#shadow)"/>
<!--Left Accent Border-->
    <rect x="30" y="110" width="8" height="90" rx="4" fill="#3f51b5"/>
<!--Title-->
    <text x="55" y="140" font-weight="600" font-size="16" fill="#202124">Developer Machine</text>
<!--Code Box-->
    <rect x="55" y="152" width="270" height="32" rx="4" fill="#202124"/>
    <text x="65" y="173" font-family="monospace" font-size="13" font-weight="bold" fill="#4caf50">$&gt;</text>
    <text x="90" y="173" font-family="monospace" font-size="13" fill="#e8eaed">python -m prg32 store publish</text>
  </g>
<!--================= CARTRIDGE STORE (CENTER) =================-->
  <g transform="translate(0, 0)">
<!--Base Card-->
    <rect x="400" y="60" width="280" height="480" rx="12" fill="#ffffff" filter="url(#shadow)"/>
<!--Top Header Ribbon-->
    <rect x="400" y="60" width="280" height="6" fill="#3f51b5" clip-path="url(#storeClip)"/>
<!--Store Title-->
    <text x="540" y="100" text-anchor="middle" font-weight="600" font-size="18" fill="#202124">Cartridge Store</text>
<!--Node 1: API Publish Bundle-->
    <rect x="420" y="125" width="240" height="60" rx="8" fill="#f8f9fa" stroke="#e8eaf6" stroke-width="2"/>
<!--POST Badge-->
    <rect x="435" y="144" width="38" height="22" rx="4" fill="#e3f2fd"/>
    <text x="442" y="160" font-size="11" font-weight="700" fill="#1565c0">POST</text>
<!--Endpoint Text-->
    <text x="482" y="160" font-size="13" font-family="monospace" font-weight="600" fill="#3f51b5">/api/publish/bundle</text>
<!--Node 2: Pending Editor Review-->
    <rect x="430" y="220" width="220" height="50" rx="25" fill="#fff8e1" stroke="#ffecb3" stroke-width="1"/>
    <text x="540" y="250" text-anchor="middle" font-size="14" font-weight="600" fill="#f57f17">Pending Editor Review</text>
<!--Node 3: Catalog Database-->
    <rect x="420" y="340" width="240" height="170" rx="8" fill="#3f51b5"/>
<!--DB Styling Header-->
    <path d="M420 348 A8 8 0 0 1 428 340 L652 340 A8 8 0 0 1 660 348 L660 380 L420 380 Z" fill="#303f9f"/>
    <text x="540" y="365" text-anchor="middle" font-size="15" font-weight="600" fill="#ffffff">Catalog</text>
<!--DB Rows Mockup-->
    <rect x="440" y="405" width="200" height="16" rx="4" fill="#5c6bc0"/>
    <rect x="440" y="435" width="160" height="16" rx="4" fill="#5c6bc0"/>
    <rect x="440" y="465" width="180" height="16" rx="4" fill="#5c6bc0"/>
  </g>
<!--Store Internal Flows-->
  <path d="M 540 185 L 540 210" fill="none" stroke="#9e9e9e" stroke-width="2" marker-end="url(#arrowSecondary)"/>
  <path d="M 540 270 L 540 332" fill="none" stroke="#9e9e9e" stroke-width="2" marker-end="url(#arrowSecondary)"/>
<!--================= CONSUMERS (RIGHT) =================-->
  <g transform="translate(0, 0)">
<!--Consumer 1: PRG32 Device (Browse)-->
    <rect x="940" y="285" width="260" height="70" rx="8" fill="#ffffff" filter="url(#shadow)"/>
    <rect x="940" y="285" width="8" height="70" rx="4" fill="#009688"/>
    <text x="965" y="315" font-weight="600" font-size="16" fill="#202124">Browse the Store</text>
    <text x="965" y="335" font-size="13" font-weight="500" fill="#5f6368"> <tspan fill="#009688">PRG32 Device</tspan></text>
<!--Consumer 2: PRG32 Device (Download)-->
    <rect x="940" y="385" width="260" height="70" rx="8" fill="#ffffff" filter="url(#shadow)"/>
    <rect x="940" y="385" width="8" height="70" rx="4" fill="#009688"/>
    <text x="965" y="415" font-weight="600" font-size="16" fill="#202124">Download Cartridges</text>
    <text x="965" y="435" font-size="13" font-weight="500" fill="#5f6368"><tspan fill="#009688">PRG32 Device</tspan></text>
<!--Consumer 3: Developer Machine (Download)-->
    <rect x="940" y="485" width="260" height="70" rx="8" fill="#ffffff" filter="url(#shadow)"/>
    <rect x="940" y="485" width="8" height="70" rx="4" fill="#3f51b5"/>
    <text x="965" y="510" font-weight="600" font-size="16" fill="#202124">Download with Python</text>
    <rect x="965" y="520" width="230" height="24" rx="4" fill="#202124"/>
    <text x="972" y="536" font-family="monospace" font-size="11" font-weight="bold" fill="#4caf50">$&gt;</text>
    <text x="990" y="536" font-family="monospace" font-size="11" fill="#e8eaed">python -m prg32 store download</text>
  </g>
<!--================= API REQUEST LABELS (PILLS) =================-->
<!--Pill 1: GET /api/games-->
  <g transform="translate(800, 290)">
    <rect x="0" y="0" width="120" height="24" rx="12" fill="#e8f5e9" filter="url(#shadow)"/>
    <text x="12" y="16" font-size="12" font-weight="700" fill="#2e7d32">GET</text>
    <text x="40" y="16" font-size="12" font-family="monospace" fill="#37474f">/api/games</text>
  </g>
<!--Pill 2: GET /api/games/<id>/download-->
  <g transform="translate(725, 390)">
    <rect x="0" y="0" width="205" height="24" rx="12" fill="#e8f5e9" filter="url(#shadow)"/>
    <text x="12" y="16" font-size="12" font-weight="700" fill="#2e7d32">GET</text>
    <text x="40" y="16" font-size="12" font-family="monospace" fill="#37474f">/api/games/&lt;id&gt;/download</text>
  </g>
<!--Pill 3: GET /api/games/<id>/download-->
  <g transform="translate(730, 490)">
    <rect x="0" y="0" width="205" height="24" rx="12" fill="#e8f5e9" filter="url(#shadow)"/>
    <text x="12" y="16" font-size="12" font-weight="700" fill="#2e7d32">GET</text>
    <text x="40" y="16" font-size="12" font-family="monospace" fill="#37474f">/api/games/&lt;id&gt;/download</text>
  </g>
</svg>

## Configuration and Connection

### Board Configuration (Setup Menu)

In the Setup menu, you can set up the connection to the cartridge store. The setup page provides manual Cartridge Store URL entry, automatic discovery, and connection testing.

Discovery order:
1. Previously saved Cartridge Store URL from NVS. 
2. Compile-time `CONFIG_PRG32_STORE_URL` flag.
3. mDNS service `_prg32store._tcp.local`.
4. `GET /.well-known/prg32-store.json` on likely local hosts.
5. Manual URL entry in the setup menu.

#### mDNS Auto-discovery
1. Connect the board to the same Wi-Fi network as the store.
2. Enter setup mode.
3. Open `CARTRIDGE STORE`.
4. Select `AUTO-DISCOVER`.
5. When a URL is found, press SELECT to save it.

The store advertises `_prg32store._tcp` on port `5080`.

> [!NOTE]
> mDNS is not available in QEMU.

#### Manual IP Entry
1. Enter setup mode.
2. Open `CARTRIDGE STORE`.
3. Select `MANUAL ENTRY`.
4. Enter either a bare IPv4 address such as `192.168.1.42` or a full URL such as `http://192.168.1.42:5080`.
5. Confirm the entry to save it in NVS.

Bare IPv4 addresses are expanded to `http://<address>:5080`.

#### Hardcoding the Store URL
For fixed classroom deployments, you can bake the store URL directly into the firmware. Set `CONFIG_PRG32_STORE_URL` in `menuconfig` or append it to the relevant `profiles/sdkconfig.defaults` file before building:

```text
CONFIG_PRG32_STORE_URL="http://192.168.1.42:5080"
```

You can also set or clear the Cartridge Store URL locally using the Python CLI, which updates your `profiles/sdkconfig.defaults.local` file without modifying tracked files:

```bash
# Set the Cartridge Store URL
python3 -m prg32 store set-url "http://192.168.1.42:5080"

# Clear the local URL override
python3 -m prg32 store clear-url
```

### Host Tools Configuration (Python)

When using the host-side Python tooling (e.g., publishing or downloading from your PC), you can pass the configuration as CLI flags (`--store-url` and `--token`) or save them in a JSON config file to avoid typing them every time. CLI flags override the JSON config. If a scheme (like `http://` or `https://`) is not provided in the URL, `https://` will be used by default.

Create `~/.prg32/config.json` (or `%USERPROFILE%\.prg32\config.json` on Windows):

```json
{
  "store_url": "http://192.168.1.42:5080",
  "store_token": "replace-with-classroom-token"
}
```

## Downloading and Installing Cartridges

CartridgeStore provides a shared classroom catalog for `.prg32` artifacts. QEMU and physical firmware use different architecture strings (`qemu` and `esp32c6`). The devices can only see and download compatible cartridges.

Two installation paths are available:

### On-Device Installation
After obtaining a connection to a Cartridge Store, you can browse available
cartridges, view metadata/colophon, and download a cartridge into one of the
eight available slots (`cart0` through `cart7`).

1. Enter setup mode.
2. Open `BROWSE STORE`.
3. Scroll the catalog and choose a compatible game.
4. Select a cartridge slot.
5. Download the cartridge.
6. The `INSTALLED` screen names the slot and offers three keys:
   - **START/SELECT**: back to the main menu (PRG32 SETUP), where
     `RUN CARTRIDGE` lists the new game;
   - **A**: run the game now;
   - **B**: back to the game's page in the Store.

### Host Tool Installation
You can discover stores, list games, and download cartridges using the Python host tools:

```bash
# Discover a store on the LAN
python3 -m prg32 store-discover

# List available games
python3 -m prg32 store-list --store-url http://192.168.1.42:5080

# Download a cartridge and upload it to the board
python3 -m prg32 store-download org.uniparthenope.tetris-c \
  --store-url http://192.168.1.42:5080 \
  --architecture esp32c6 \
  --out build-esp32c6/tetris-c.prg32

python3 -m prg32 upload build-esp32c6/tetris-c.prg32 \
  --url http://192.168.4.1
```

### ABI Validation
Both paths validate the cartridge ABI before deployment. Store downloads accept
the current hash and the two compatible historical portable hashes listed in
[the ABI guide](../software/abi.md); other ABI mismatches, missing required
features, unsupported import models, and incompatible legacy load addresses are
rejected. Rebuild incompatible cartridges with `--portable` from the matching
PRG32 checkout.

## Preparing Cartridges for the Store

A `.prg32` artifact contains one linked cartridge architecture. Build and publish separate artifacts for physical ESP32-C6 hardware and the QEMU graphics workflow:

```bash
# Physical board variant.
python3 -m prg32 cartridge build ... \
  --portable \
  --out build-esp32c6/game.prg32

# QEMU variant.
python3 -m prg32 cartridge build ... \
  --portable \
  --out build-qemu/game.prg32
```

### Store-Ready Metadata
The optional `PRG32META` trailer turns a cartridge into a monolithic store artifact containing metadata, an icon, an optional screenshot, an optional signature, and an optional colophon.

Create the executable cartridge first, then append metadata:

```bash
python3 -m prg32 attach-metadata \
  build-esp32c6/asteroids.prg32 \
  --metadata metadata.json \
  --icon icon.png \
  --screenshot screenshot.png \
  --colophon colophon.json \
  --architecture esp32c6 \
  --out dist/asteroids-esp32c6.prg32
```

Inspect the trailer:

```bash
python3 -m prg32 inspect-metadata dist/asteroids-esp32c6.prg32
```

See [cartridge_metadata.md](cartridge_store.md) for the binary trailer and metadata ABI, [colophon_abi.md](/docs/software/colophon_abi.md) for the colophon ABI, and [cartridge_store.md](cartridge_store.md) for the setup-mode integration contract.

> [!NOTE]
> The external [DeviceDemo repository](https://github.com/riscv-prg32/DeviceDemo) contains its own cartridge metadata, colophon, Store bundle manifest, and build/publish instructions for the `esp32c6` and `qemu` variants.

### Building Portable Examples
Build every checked-in game and feature example as a portable cartridge and prepare flat CartridgeStore bundles:

```bash
python3 tools/prg32_build_portable_examples.py --clean
```
The output directory defaults to `build-portable-examples`; `--out-dir` takes another one, inside the repository or not. For each example, the script runs `python3 -m prg32 cartridge build --portable` and writes a `.prg32` file plus `esp32c6` and `qemu` publishing bundles (`--architecture` keeps one of them). Run it after sourcing ESP-IDF's `export.sh`, which puts the RISC-V compiler on the `PATH`.

The entry-point prefix comes from the example's folder: `<game>_<variant>` for a game (`pong_ascii`, `pong_c`) and `<feature>` or `<feature>_c` for a feature demo. The assembly Space Invaders games are the exception, with the prefix `invaders_ascii` and `invaders_graphics`; their C version uses `space_invaders_c`. `tests/test_build_portable_examples.py` checks that every example defines the prefix the script passes.

## Publishing to the Cartridge Store

Current Cartridge Store deployments accept zip bundles at `/api/publish/bundle`. Uploads may require a session or Bearer token and are submitted for editor review before they appear in the public catalog.

### Using Python Host Tools

**Build and publish a C cartridge directly:**
```bash
python3 -m prg32 publish \
  examples/games/tetris/c/game.c \
  --portable \
  --entry-prefix tetris_c \
  --name tetris-c \
  --id org.uniparthenope.tetris-c \
  --version 1.0.0 \
  --summary "Tetris for PRG32" \
  --architecture esp32c6 \
  --store-url http://192.168.1.42:5080
```

**Pack and publish a multi-architecture bundle:**
```bash
python3 -m prg32 pack-bundle \
  --manifest build-esp32c6/tetris-bundle/manifest.json \
  --out tetris.zip

python3 -m prg32 publish-bundle tetris.zip \
  --store-url http://192.168.1.42:5080
```

### Manual Publishing

Alternatively, you can manually create the metadata bundle and upload it via the API.

**1. Create a bundle directory:**
```bash
mkdir -p build/store/hello_world
cp build-esp32c6/hello_world.prg32 \
  build/store/hello_world/hello_world-esp32c6.prg32
cp build-qemu/hello_world.prg32 \
  build/store/hello_world/hello_world-qemu.prg32
```

**2. Create `build/store/hello_world/manifest.json`:**
```json
{
  "abi": "prg32-metadata-1.0",
  "id": "org.uniparthenope.hello-world",
  "title": "Hello World",
  "version": "1.0.0",
  "summary": "Minimal PRG32 hello world cartridge.",
  "authors": [
    {
      "name": "Your Name",
      "affiliation": "Your Course Or Lab"
    }
  ],
  "tags": ["example", "assembly", "hello-world"],
  "architectures": [
    {
      "id": "esp32c6",
      "file": "hello_world-esp32c6.prg32"
    },
    {
      "id": "qemu",
      "file": "hello_world-qemu.prg32"
    }
  ]
}
```

**3. Package it:**
```bash
cd build/store/hello_world
zip -r ../hello_world-1.0.0.zip manifest.json \
  hello_world-esp32c6.prg32 \
  hello_world-qemu.prg32
cd ../../..
```

**4. Publish with `curl`:**
```bash
curl -X POST "$PRG32_STORE_URL/api/publish/bundle" \
  -H "Authorization: Bearer $PRG32_STORE_TOKEN" \
  -F "bundle=@build/store/hello_world-1.0.0.zip"
```
*(If the store does not require authentication, omit the `Authorization` header.)*

**5. Verify the catalog:**
```bash
curl "$PRG32_STORE_URL/api/games"
curl "$PRG32_STORE_URL/api/games/org.uniparthenope.hello-world"
```
*(If the upload response says `status: pending`, an editor must verify the submission before these catalog requests show the new cartridge.)*

**6. Final smoke test (download & upload):**
```bash
curl "$PRG32_STORE_URL/api/games/org.uniparthenope.hello-world/download?architecture=esp32c6&version=1.0.0" \
  --output build-esp32c6/hello_world_from_store.prg32

python3 -m prg32 upload \
  build-esp32c6/hello_world_from_store.prg32 \
  --url http://192.168.4.1
```

## Store Client API

Firmware clients uses compact REST calls:

| Method | Path                                                          | Purpose                                                                                                                  |
| ------ | ------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------ |
| `GET`  | `/api/games`                                                  | list games, versions, and available architectures                                                                        |
| `GET`  | `/api/games/<id>`                                             | fetch one game detail record                                                                                             |
| `GET`  | `/api/games/<id>/icon`                                        | fetch icon bytes                                                                                                         |
| `GET`  | `/api/games/<id>/screenshot`                                  | fetch screenshot bytes if available                                                                                      |
| `GET`  | `/api/games/<id>/colophon`                                    | fetch compact colophon JSON                                                                                              |
| `GET`  | `/api/games/<id>/download?architecture=esp32c6&version=1.0.0` | download `.prg32`. The firmware should request `architecture=esp32c6`. QEMU hosts should<br>request `architecture=qemu`. |

From each catalog entry the setup screen reads `id`, `title`, `latest_version` (or
`version` when that is missing), `summary`, `architectures`, and `tags`, and sends the
`id` and version back unchanged in the download request. The console keeps the id
and version at their full length, so a store may use ids of any length; only
titles and summaries are cut to fit the screen. See
[Long store ids](#long-store-ids-2026-11-15).

## Store Compatibility Check (2026-10-29)

Every cartridge listed by `GET /api/games` on
`https://store.prg32.uniparthenope.it` (32 games, latest versions) was
downloaded for both architectures, uploaded with the `run` command over the
[device protocol](../software/usb_protocol.md) into one slot, and watched for
12 s on the ESP32-C6 prototype (8 s on QEMU). A cartridge passed when the upload
succeeded, the serial log showed no panic or reboot, and the device still
answered HELLO.

| Result | ESP32-C6 `breadboard1` | QEMU |
|---|---|---|
| Portable cartridges (30) | all ran without faults | all ran without faults |
| `it.uniparthenope.space_invaders` 1.0.0 | accepted, then `Load access fault` | refused at upload |
| `it.uniparthenope.terraforge` 1.0.0 | accepted, then `Load access fault` | refused at upload |

The two failing entries are legacy absolute-import cartridges (header v1,
`load_addr` 0x408023a0 on ESP32-C6 and 0x40381950 on QEMU). Their calls into
the firmware use absolute addresses that match no function in the current
firmware, nor in the unmodified firmware of commit `1ca120b` or a September
2026 build, so they cannot run on any firmware checked here. On ESP32-C6 the
loader accepts them because only the load address can be checked for a v1
header. Rebuild them with `cartridge build --portable` and publish new
versions.

Free heap did not fall when the same cartridges were loaded repeatedly. Some
cartridges start firmware services on first use; on the board this lowered
free heap once, by about 22 KiB across the whole series.

## Whole-Store Check (2026-11-01)

Every cartridge listed by `GET /api/games` (34 games, latest versions, SHA-256
checked) on firmware `82b8925`. On the two firmware targets each was uploaded with
`run` into one slot and given all 11 keys, with the serial log watched for faults.
PRG32-Qt ran 900 frames with an input sweep in its headless runner; PRG32-iOS ran 300
frames with an input sweep in its portable core. PRG32-Qt and PRG32-iOS were built
from their `feat/firmware-abi-1.8-alignment` branches.

| Result | ESP32-C6 `breadboard1` | QEMU | PRG32-Qt | PRG32-iOS |
|---|---|---|---|---|
| Portable cartridges (32) | all ran, no faults | all ran, no faults | all passed | all ran and drew |
| `it.uniparthenope.space_invaders` 1.0.0 | accepted, then `Instruction access fault` | refused at upload | refused | refused |
| `it.uniparthenope.terraforge` 1.0.0 | accepted, then `Load access fault` | refused at upload | refused | refused |

The two failures are the legacy cartridges of the
[compatibility check](#store-compatibility-check-2026-10-29). The board restarted and
kept answering after each. This check shows that each cartridge starts, draws, and
survives input. It does not judge each game's rules, and no audio was listened to.
For the cartridges with rooms, see
[real cartridges](../software/multiplayer_protocol.md#real-cartridges-2026-11-01).

## Whole-Store Check (2026-12-07)

Every cartridge of the Store catalog (38, latest versions, SHA-256 checked)
ran on all five targets, on `development` after Bluetooth was removed and the
consoles' free-heap targets were set
([memory](../hardware/memory.md#free-heap-while-playing)). On the boards each
cartridge was uploaded over HTTP into `cart5` and selected, played for 5 s
to measure frames per second from `diag.frame_count`, given all 11 keys
through `POST /api/key`, and checked for a running main loop (the frame count
went up), no restart (the uptime never went back), a changed screen, and the
free heap. QEMU (ESP32-C3 machine) used the device protocol and the monitor's
screen dumps, as in the [2026-11-04 check](#whole-store-check-2026-11-04).
PRG32-Qt and PRG32-iOS played each cartridge headless with an input sweep.
Evidence: [`evidence/platform-alignment-2026-12-07/`](../../evidence/platform-alignment-2026-12-07/checks.txt).

| Result | ESP32-C6 `pcb1` | ESP32-P4 | QEMU | PRG32-Qt | PRG32-iOS |
|---|---|---|---|---|---|
| Portable cartridges (36) | all ran, 11/11 keys, no restart | all ran, 11/11 keys, no restart | all ran, 11/11 keys, no restart | 36 passed (900 frames) | 36 ran and drew |
| `space_invaders`, `terraforge` (legacy) | accepted, then a panic; the board restarted | refused at upload | refused at upload | skipped (not portable) | refused as legacy |
| Free heap, games without tiles | 113,308 to 113,748 B | 143,996 to 153,884 B | about 66.8 KB, 34 KB after Galleria (below) | - | - |

The first run found three firmware allocations that a game made and never
gave back, so every later game had less heap (the C6 fell to 91,692 B): the
metrics upload task after Performance Test, the tile buffers after the first
tile game, and the `scores` partition's NVS page table after the first score
call. The figures above are after the fix; see
[heap a game leaves behind](../hardware/memory.md#heap-a-game-leaves-behind).
Games that use tiles (Platformer, Wing Commander, both Galleria editions,
Sensational Soccer, Skipass Madness, You Have Got Pizza Deluxe) have up to
about 12 KB less while they run (C6 lowest 102,368 B, P4 132,580 B) and give
it back when they end.

Frame rates on the C6 over 5 s, in each game's first screens: 21 of 36 at 20
or more, Entomo 8.1 and Pompeii 2.2.0 8.6 (the Store's current version), the
rest 11.7 to 19.6. On the P4 33 of 36 at 20 or more, the lowest Entomo at
16.7. Walking in Pompeii on the C6 runs at 11 to 13 frames per second with
2.2.0 and 14 to 16.6 with 2.2.1, which builds its 3D renderer at `-O2`
(not yet published on the Store).

Not explained yet: on QEMU the first Galleria run left about 32.6 KB of heap
allocated for good (66.8 to 34.1 KB); a second Galleria run took no more, and
neither board shows it. Every later cartridge still ran.

## Whole-Store Check (2026-11-04)

The [2026-11-01 check](#whole-store-check-2026-11-01) was repeated on the
`development-c6` firmware for both firmware targets (34 games, latest versions,
SHA-256 checked). Each cartridge was uploaded with `run` into one slot and given all
11 keys. Each key was checked to be released again, which shows the main loop kept
running. The screen was compared before and after the keys, and the serial log was
watched for faults. QEMU ran once with an audio player connected, as
`prg32 qemu run` does, and once with the audio port left unconnected, as
`prg32 qemu run --no-audio` does.

The first run, on `c53c491`, found two bugs:

- **QEMU froze at the first frame of every cartridge** when no audio player read
  the audio port, and sometimes when the player fell behind. The audio task held
  the lock that `prg32_audio_cartridge_start()` takes while it waited, with no
  limit, for the player's credit. See
  [No Audio Player](../usage/qemu.md#qemu-audio-uart-redirection).
- **A cartridge's scoreboard stopped the device protocol** on both targets.
  `org.riscv-prg32.spiriti-napoli97` opens `prg32_scoreboard_show()` on START.
  That screen waited for a key while holding the cartridge, so the next `run`
  upload waited for good. See the
  [device protocol record](../software/usb_protocol.md#2026-11-04-a-cartridges-scoreboard-no-longer-stops-the-receiver).

The fixed firmware also stops the audio task from being replaced while the old
one still runs. That race hung QEMU while starting a cartridge; see
[one task at a time](../software/audio_track_internals.md#keeping-the-i2s-queue-fed-on-esp32-c6).
With all three fixes:

| Result | ESP32-C6 `breadboard1` | QEMU with player | QEMU without player |
|---|---|---|---|
| Portable cartridges (32) | all ran, 11/11 keys, no faults | all ran, 11/11 keys, no faults | all ran, 11/11 keys, no faults |
| `it.uniparthenope.space_invaders` 1.0.0 | accepted, then a panic; the board restarted | refused at upload | refused at upload |
| `it.uniparthenope.terraforge` 1.0.0 | accepted, then a panic; the board restarted | refused at upload | refused at upload |

The two failures are the legacy cartridges of the
[compatibility check](#store-compatibility-check-2026-10-29). Free heap stayed
between 105 and 120 KB on the board and between 93 and 138 KB on QEMU. The
multiplayer cartridges logged WebSocket connection errors because no multiplayer
server ran on the saved address. Blackjack, Input Tester, Platformer and
Raycaster showed the same screen before and after the keys, on at least one
target. This check does not judge each game's rules.

## Store Key Check (2026-10-30)

Every cartridge listed by `GET /api/games` (32 games, latest versions, SHA-256
checked) was uploaded with `run`, given 3 s to start, and sent LEFT, RIGHT, UP, DOWN,
A, B, START, and the chord A+B through the
[KEY message](../software/usb_protocol.md#key-messages), each held for 200 ms.
A key passed when the device reported it down and later released it, which also
shows the main loop was still running.

| Result | ESP32-C6 `prototype1` | QEMU |
|---|---|---|
| Portable cartridges (30) | all 8 steps passed, no faults | all 8 steps passed, no faults |
| `it.uniparthenope.space_invaders` 1.0.0 | accepted, then `Load access fault` before any key | refused at upload |
| `it.uniparthenope.terraforge` 1.0.0 | accepted, then `Illegal instruction` before any key | refused at upload |

The two failures are the legacy cartridges described in the
[compatibility check](#store-compatibility-check-2026-10-29); the panic now
depends on where the firmware's functions moved.

On ESP32-C6 a test build, not part of the repository, also logged what each
cartridge's own input calls returned through the ABI table. The 30 portable
cartridges received all seven keys. 29 also received A+B; in
`org.riscv-prg32.spiriti-napoli97` START on the title screen opens
`prg32_scoreboard_show()`, a firmware screen that reads input outside the ABI
table, so that A+B did not pass through the logged calls.

The 30 portable cartridges were then run again on the ESP32-C6 with screenshots
before and after START, A, and a held RIGHT. In 20 the screen changed by more
than twice what the cartridge's own animation changes when idle. In the other 10
(Asteroids, Audio Pan Test, Bach, Frogger, Pac-Man, Poing, Pong, Performance Test,
Spiriti, and Wing Commander) animation hides the effect in this comparison, so
they rely on the logged calls above. Neither check judges each game's rules. The [key gameplay check](../../tests/key_gameplay/README.md) does that for a
purpose-built game.

## Long Store Ids (2026-11-15)

Downloading `org.riscv-prg32.pompeii-the-last-song-of-vesuvius` 2.1.0 from the setup
screen failed with `FAILED: 400`. The firmware kept catalog ids in a 48-byte buffer,
so this 49-character id reached the store cut to 47 characters. Requests from a
computer to `https://store.prg32.uniparthenope.it`:

| Request | Answer |
|---|---|
| Full id, `architecture=esp32c6&version=2.1.0` | `200`, 57,001 bytes of `application/vnd.prg32.cartridge` starting `PRG2` |
| The id cut to 47 characters | `400 {"error":"game not found"}` |
| Full id, `version=latest` | `400 {"error":"version not found"}` |

The cartridge in the store was correct. The setup screen now keeps each entry's id
and version as exact heap copies (`json_string_dup()` in
`components/prg32/prg32_setup_store.c`), reads the version from `latest_version`,
which the store sends, before `version`, which it does not, and sizes the download
URL to fit. Titles may be 47 characters, and the list shows 24 of them. No entry
is left out because of its length.

| Check | Result |
|---|---|
| The catalog (38 games) read as the firmware now does, in Python | Every entry gives exactly the catalog's `id` and `latest_version`; Pompeii requests the full id |
| `tests/test_store_catalog.py` | Passes: ids and versions are not fixed buffers, `latest_version` comes first, the URL is sized to fit, and entries are freed |
| `python3 -m prg32 esp32c6 build -p breadboard2 -s -k`, `python3 -m prg32 qemu build -s -k` | Build; `prg32_cart_exec` stays at 0x408023a0 |
| `python3 -m prg32 test` and the CI checks | Pass |

Not exercised: a download on the board. Browsing now holds about 50 bytes per id
instead of a fixed 48, freed when the store screen closes.

Since 2026-12-25 the catalog and the downloads run on a task of their own, with
the stack a TLS connection needs ([Store connections](../hardware/memory.md#store-connections)).

## Troubleshooting

A message in the Store screens stays until A or B (**A/B CONTINUE**), then
returns to the screen before it; `SAVED` and `CLEARED` also continue by
themselves after a second.

| Symptom | Likely cause | Fix |
|---|---|---|
| `CONFIGURE STORE FIRST` in `BROWSE STORE` | No store URL configured | Use `CARTRIDGE STORE` -> `AUTO-DISCOVER` or `MANUAL ENTRY` |
| `UNAVAILABLE` in `BROWSE STORE` | Wi-Fi not connected or store down | Check Wi-Fi and ping the store from a PC |
| `NO GAMES` in `BROWSE STORE` | The store's catalog is empty | Publish a game to the store |
| `UNAVAILABLE: NO NETWORK` in `BROWSE STORE` | No network interface was started. On QEMU the emulated Ethernet starts only when a game joins multiplayer (before 2026-12-05 the request aborted the firmware and QEMU restarted) | On a board, set up Wi-Fi first. On QEMU, upload games with `prg32 qemu upload` or over the [device protocol](../software/usb_protocol.md) |
| `UNAVAILABLE: INVALID CATALOG` | Store returned an unknown JSON format, or a single game is too large for the parser. | Verify the store catalog endpoint returns a top-level array, or a JSON object containing a `games`, `items`, or `cartridges` array. Ensure game records are small. |
| `NOT FOUND` after `AUTO-DISCOVER` | mDNS unreachable across Wi-Fi | Use `MANUAL ENTRY` with the store IP address |
| `NOT COMPATIBLE WITH THIS FIRMWARE` | No matching architecture in catalog | Publish the matching architecture variant first |
| `TOO LARGE` during download | Cartridge exceeds slot partition | Re-flash with a larger partition, or use a smaller cartridge |
| `FAILED: 400` during download | The store refused the request. Firmware before the [long ids fix](#long-store-ids-2026-11-15) cut ids over 47 characters, and the store answered `game not found` | Update the firmware. To see the store's answer, request `/api/games/<id>/download?architecture=esp32c6&version=<version>` with `curl`: its JSON body names the error |
| `401` from `prg32_game.py publish` | Missing or invalid API token | Add `--token` or set `store_token` in `~/.prg32/config.json` |
| `publish failed: HTTP 400: invalid or missing CSRF token` and `no Store token was sent` | No token reached the Store (an empty `--token "$PRG32_STORE_TOKEN"` counts as none), so it treated the upload as a browser form | Create a token at `<store>/auth/tokens` and pass it with `--token`, or set `store_token` in `~/.prg32/config.json` |
| `the Store's HTTPS certificate could not be verified` | A python.org build of Python on macOS has no CA certificates until its installer step has run | Run `Install Certificates.command` from the Python folder in Applications, or prefix the command with `SSL_CERT_FILE="$(python3 -m certifi)"` |
| Published game is not visible | Upload is pending editor review | Ask an editor to verify the submission in Cartridge Store |
| QEMU build shows `NOT FOUND` for mDNS | Expected: mDNS is unavailable in QEMU | Set `CONFIG_PRG32_STORE_URL` in `profiles/sdkconfig.defaults.qemu` |

### Common Missing Tool Fixes

| Symptom | Likely cause | Fix |
|---|---|---|
| `idf.py: command not found` | ESP-IDF shell not exported | Run `. $HOME/esp-idf/export.sh` or use ESP-IDF PowerShell |
| `missing tool: riscv32-esp-elf-gcc` | ESP-IDF toolchain missing or not on `PATH` | Run `./install.sh esp32c3,esp32c6`, then export ESP-IDF |
| `ninja: command not found` | Host build tool missing | Install Ninja with the platform package manager |
| QEMU build cannot find virtual RGB component | Wrong target or defaults | Use `esp32c3` and `profiles/sdkconfig.defaults.qemu` |
| Physical display is black | QEMU build flashed to board or wrong pins | Rebuild `build-esp32c6` with `profiles/sdkconfig.defaults`; check `idf.py menuconfig` |
| Upload cannot reach board | Host is not on PRG32 Wi-Fi or wrong URL | Connect to `PRG32` AP and use `http://192.168.4.1` |
| Store publish returns `401` | Missing or invalid token | Ask for the classroom token or omit auth only on open stores |
| Store publish returns `400` | Bad manifest or zip layout | Check `manifest.json` and `unzip -l` output |

## TODO
### 3. `GET /.well-known/prg32-store.json` on likely local hosts

**Not implemented for discovery scanning.**

- **In Firmware:** The firmware completely skips this step. It does not scan IP ranges or attempt to `GET /.well-known/prg32-store.json` on fallback addresses if mDNS fails.
- **In Python Tools:** The python tool (`store_discover`) does query `/.well-known/prg32-store.json`, but **only** on hosts it _already discovered_ via mDNS, in order to extract metadata (`name` and `abi`). It does not blindly ping IP addresses to discover them.
- **In Firmware Manual Entry:** The `prg32_store_ping()` function in firmware performs a `GET` to the `.well-known` endpoint to validate ABI compatibility, but it is currently unused in the codebase (not even during manual entry).
