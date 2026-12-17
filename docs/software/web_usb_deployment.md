# Web-to-USB Cartridge Deployment

This guide explains how a web application deploys a `.prg32` cartridge to a
PRG32 console through the browser's Web Serial API and the
[`prg32-io-1.0` device protocol](usb_protocol.md). It is the implementation
contract for the two companion web applications:

- [PRG32-Construction-Kit](https://github.com/riscv-prg32/PRG32-Construction-Kit):
  deploys the cartridge a student just compiled;
- [CartridgeStore](https://github.com/riscv-prg32/CartridgeStore): installs a
  published cartridge from the catalog.

Both use the same browser client and the same device behavior. Only where the
cartridge bytes come from, and what is checked before sending them, differs.
The wire format is defined once in [usb_protocol.md](usb_protocol.md); this
page does not repeat it.

## Status (reviewed 2026-10-29)

| Application | State |
|---|---|
| PRG32-Construction-Kit | Implemented: Deploy page, **USB device** (`static/js/usb_deploy.js`). |
| CartridgeStore | Implemented: game page, **Install on a PRG32 over USB** (`static/js/usb_install.js`). |

Both load the same client, `static/js/prg32_usb_protocol.js` (client version
`2026-10-29`), byte for byte; each repository's tests compare the two copies
when the repositories are checked out side by side. On 2026-10-29 that module
ran on the physical ESP32-C6 prototype through the Construction-Kit's
`tools/usb_device_check.mjs`: a Kit-style `store` and a Store-served `run`
both passed 8/8 in about 1.7 s. The two pages are tested in Chromium with a
pretend device. The same day both pages ran in desktop Chrome on macOS with a
person picking the port in Chrome's chooser: the Store game page installed
DeviceDemo into `cart5` with **run**, then the Construction-Kit Deploy page
deployed its DeviceDemo build to `cart5` with **run**. Both reported the
cartridge running and the console did not restart. Chrome closes the chooser at
once when the button is pressed by browser automation, so this check needs a
person.

Firmware from 2026-10-30 onward also adds the KEY message behind a `keys` HELLO
capability ([Key messages](usb_protocol.md#key-messages)). The web client needs
no change; a virtual controller in the Construction-Kit or CartridgeStore would
be an optional follow-up. Later the same day the key names `C`, `D`, `L` and `R`
joined the list. A virtual controller should take the names from the HELLO `keys`
field instead of copying the list. PRG32-Qt implements the message on its
`feat/firmware-abi-1.8-alignment` branch (2026-11-01, not yet merged).

Firmware from 2026-12-03 onward adds the SAVE_LIST, SAVE_EXPORT, SAVE_IMPORT,
and SAVE_DELETE messages behind a `saves` HELLO capability
([Save messages](usb_protocol.md#save-messages)). The web client needs no
change. Open follow-ups, recorded here because those repositories are changed
in their own projects: a save backup and restore page in the Construction-Kit
or CartridgeStore would be optional, and should take its message numbers and
limits from the protocol page; PRG32-Qt must keep `saves` out of its HELLO
capabilities until it implements the messages over its own save storage
(a later Phase F increment; increment 3 was the boards' own flash). Since
2026-12-06 the first SAVE_LIST page also carries a `store` object of counters
([store counters](save_abi.md#store-counters)); hosts that do not read it need
no change. A page that reaches a board over the network can use
`GET /api/saves` and `POST /api/saves/import` ([Saves](api.md#saves)) instead.

Firmware from 2026-12-05 onward adds the AUDIO_SELFTEST message behind an
`audio_selftest` HELLO capability ([Audio self-test](usb_protocol.md#audio-self-test),
Phase D increment 15). The web client needs no change. Open follow-up:
PRG32-Qt, whose engine is its own C++ port, could answer the message from that
engine with the same scenarios, and its hashes would then compare the Qt
engine with the golden vectors; until then it must keep `audio_selftest` out
of its HELLO capabilities.

Firmware from 2026-12-05 onward (Phase D increment 17) also adds the
AUDIO_STRESS message behind an `audio_stress` HELLO capability
([Audio stress test](usb_protocol.md#audio-stress-test)). The web client
needs no change. Open follow-up: PRG32-Qt could drive its own engine the same
way and report its render time; until then it must keep `audio_stress` out of
its HELLO capabilities.

Firmware from 2026-12-06 onward (Phase E increment 5) adds the TYPE message
behind a `type` HELLO capability
([Type messages](usb_protocol.md#type-messages)). The web client needs no
change. Open follow-ups: a text box in the Construction-Kit or CartridgeStore
could send it, in pieces of 32 characters with a resend while the device
answers `typed keys not read yet`; PRG32-Qt, which must provide
`prg32_read_key()` before it loads ABI 1.16 cartridges, should then answer
TYPE from the same queue, and keep `type` out of its HELLO capabilities until
it does. A page that reaches the board over the network rather than USB can
send the same JSON to [`POST /api/type`](api.md#typed-text) (Phase E
increment 9), which refuses with HTTP 400 and the same error texts.

Firmware from 2026-12-05 onward answers a refused HTTP request with its real
status (400 for a bad request, 403 when upload is disabled) instead of 500
([common conventions](api.md#common-conventions)). This page's Web Serial
clients do not use the HTTP API. The Construction-Kit's network deploy
(`prg32_construction_kit/deploy.py`, `tools/delivery_check.py`) checks only
for 200, and its `tests/fake_prg32.py` already answers 400, so no follow-up
is needed; CartridgeStore never calls the board's HTTP API.

Firmware from 2026-10-30 onward adds the WIFI_SCAN, WIFI_SET, and WIFI_FORGET
messages behind a `wifi` HELLO capability
([Wi-Fi messages](usb_protocol.md#wi-fi-messages)). The web client needs no
change; a Wi-Fi page in the Construction-Kit or CartridgeStore would be an
optional follow-up. PRG32-Qt must keep `wifi` out of its HELLO capabilities.

Firmware from 2026-10-30 onward defaults to a 128 KiB window and accepts
packages up to 131,072 bytes. Existing packages keep working, and the web client
reads the limits from HELLO. PRG32-Construction-Kit
`tools/build_qemu_firmware.py` (`CART_MAX_SIZE = 64 * 1024`) must still be raised
before it can handle a package larger than 64 KiB. PRG32-Qt accepts 131,072 bytes
and eight slots on the same branch.

Firmware from 2026-10-29 onward adds `runtime.heap_free` and
`runtime.heap_largest` to HELLO ([HELLO response](usb_protocol.md#hello-response)).
The web client ignores unknown fields and needs no change.

Firmware from 2026-12-07 onward (Phase F increment 14) adds
`runtime.uptime_ms` and `runtime.reset_reason` to HELLO. The web client
ignores them and needs no change; PRG32-Qt may report its own uptime and
`UNKNOWN` (an optional follow-up in that repository).

ESP32-P4 firmware from 2026-12-15 onward has 32 cartridge slots, `cart0` to
`cart31`, and reports `"slots":32` in HELLO
([cartridge slots](cartridges.md#cartridge-slots)); ESP32-C6 and QEMU keep
eight. Open follow-up: the web client in PRG32-Construction-Kit and
CartridgeStore should build its slot list from HELLO's `slots` instead of a
fixed `cart0` to `cart7`, so that a P4 user can choose `cart8` and later. Until
then it offers only the first eight, which work on every target.

## How it works

```text
web page (HTTPS)                         PRG32 console (resident firmware)
-----------------                        ---------------------------------
fetch cartridge bytes ──► verify SHA-256, PRG2 header, architecture
navigator.serial.requestPort()  (user gesture, user picks the device)
port.open({baudRate:115200})    ──USB CDC──►  protocol task sees the magic
HELLO                           ◄── capabilities, ABI, limits
UPLOAD_BEGIN {name,slot,size,crc32,command} ──► validate, unload, erase
UPLOAD_DATA (offset, ≤ max_chunk bytes) ×N  ──► write flash, progress bar
UPLOAD_END                      ◄── verified; running or back to setup
port.close()
```

The browser never resets the board and never enters the ROM bootloader; it
talks to the firmware that is already running. Firmware updates remain a
separate, deliberate operation (see
[publishing and flashing firmware](../usage/publishing_and_flashing_firmware.md)).

## Browser requirements

- **Chromium-based browsers** (Chrome, Edge, Opera) on desktop. Firefox and
  Safari do not implement Web Serial; show an explanation instead of the
  button (`'serial' in navigator`).
- **Secure context.** `navigator.serial` exists only on `https://` pages or
  `http://localhost`. A classroom server reached as `http://192.168.x.y:5080`
  is *not* a secure context; serve it through HTTPS (a reverse proxy with a
  certificate) or open the page on the same computer as `localhost`.
- **User gesture.** `requestPort()` must be called from a click handler.
  Previously authorized ports are available from `navigator.serial.getPorts()`
  without a prompt.
- **One owner.** Only one program can open the port. Close `idf.py monitor`,
  PlatformIO Monitor, Arduino Serial Monitor and PRG32 CLI sessions first.

Use a port filter so the chooser lists only ESP32-C6 native USB devices:

```js
const ESPRESSIF_USB_JTAG = { usbVendorId: 0x303a, usbProductId: 0x1001 };
const port = await navigator.serial.requestPort({ filters: [ESPRESSIF_USB_JTAG] });
```

## The browser client

The client is `static/js/prg32_usb_protocol.js`, an ES module with no
dependencies kept identical in both web applications. A new application
should copy it rather than re-implement framing. Besides `ProtocolSession` it
exports `choosePort`, `cartridgeInfo`, `cartridgeProblems` and
`describeSerialError`. Its required behavior, which mirrors the Python SDK in
[`prg32/usb_protocol.py`](../../prg32/usb_protocol.py):

1. **Open without touching the modem lines.** Call
   `port.open({ baudRate: 115200, bufferSize: 32768 })` and do not call
   `setSignals()`. If an application must change DTR/RTS, change both in a
   single `setSignals` call; see
   [modem-control lines](usb_protocol.md#modem-control-lines).
2. **Decode a noisy stream.** Firmware log text shares the connection.
   Search for the 8-byte magic, check version and maximum payload, wait for
   the whole payload, then verify CRC-32. Discard bad frames.
3. **Match replies by request ID** and ignore frames for other IDs, such as a
   late reply to a request that already timed out.
4. **Negotiate.** Send HELLO first. Require `protocol === "prg32-io-1.0"`.
   Use `max_chunk` when present, otherwise 1024 bytes. Check
   `runtime.cart_abi_major`, `cart_max_size` and `cart_ram_size` against the
   cartridge, and refuse `debug` when `debug_supported` is false. All of this
   happens **before** UPLOAD_BEGIN, so a refusal never erases a slot.
5. **Upload in order** and report `received / total` from each STATUS reply.
   If a chunk reply does not arrive within 5 s, send the same chunk once more;
   the firmware acknowledges an identical resend without writing it again.
6. **Finish** with UPLOAD_END and a 30 s timeout. The device holds its result
   screen for 1.2 s before answering.
7. **Read performance results** by sending the first `PERFORMANCE_GET` with
   flag bit 0 set (restart), then repeating until a `RESULT_DATA` frame has
   flag bit 0 set.
8. **Always release** the reader and writer locks and close the port in a
   `finally` block, so a failed deployment does not leave the port busy.

Minimal deployment function built on that module (call it from a click
handler):

```js
import { ProtocolSession, cartridgeInfo, cartridgeProblems, choosePort } from './prg32_usb_protocol.js';

export async function deployCartridge(bytes, { slot, command }, onProgress) {
  const session = new ProtocolSession(await choosePort());   // user gesture: first await
  await session.open();                                      // no setSignals(): see above
  try {
    const info = cartridgeInfo(bytes);
    const problems = cartridgeProblems(info, await session.hello(), command);
    if (problems.length) throw new Error(problems.join(' ') + ' Nothing was written.');
    return await session.upload(bytes, { name: info.name, slot, command }, onProgress);
  } finally {
    await session.close();
  }
}
```

The module keeps at most one `reader.read()` outstanding, so bytes that arrive
after a timeout reach the next request, and `close()` cancels the reader
before releasing it so the port is never left locked.

### Errors to present

| Source | Message to show |
|---|---|
| `NotFoundError` from `requestPort` | No device was selected; nothing was written. |
| `NetworkError`/`InvalidStateError` from `open` | The port is in use by another program; close serial monitors. |
| HELLO timeout | The console did not answer: check the cable is a data cable, the board runs PRG32 firmware, and nothing else holds the port. |
| STATUS `invalid upload metadata` | Wrong slot name, size, or command; a bug in the page. |
| STATUS `payload checksum mismatch` | USB data was corrupted; retry, then try another cable. |
| STATUS `upload length or checksum mismatch`, `failed to verify streamed cartridge` | The slot was erased; nothing runs from it. Retry. |
| STATUS `RUN FAILED` reason | The cartridge is stored but did not start; see the console's setup screen. |
| `done` on the reader | The cable was unplugged. The console erases the partial slot after 10 s and returns to setup. |

## Construction-Kit integration

The Deploy page already follows this contract: it downloads the artifact from
`/api/artifacts/<id>/download`, checks the `PRG2` magic, the 128 KiB slot
limit and the SHA-256 recorded at build time, accepts only `esp32c6`
artifacts, asks the student to confirm the slot, and shows the device's
progress. Before UPLOAD_BEGIN it checks the console's ABI, maximum size and
`debug_supported` with `cartridgeProblems`, so a refusal never erases a slot.
It also offers **Retrieve performance results**.

| Piece | File |
|---|---|
| Page controller | `static/js/usb_deploy.js` |
| Behaviour tests (Node, pretend device) | `tests/js/usb_protocol.test.mjs`, run by `tests/test_usb_protocol_js.py` |
| Real-browser tests (Chromium) | `tests/test_usb_deploy_browser.py` |
| Physical-console check | `node tools/usb_device_check.mjs PORT CARTRIDGE [slot] [store\|run]` |

The Construction-Kit's [deploy guide](https://github.com/riscv-prg32/PRG32-Construction-Kit/blob/development/docs/deploy.md)
is the student-facing description; this page is the shared technical contract.

## CartridgeStore integration

The CartridgeStore already exposes everything the browser needs:

| Need | API |
|---|---|
| Is there an ESP32-C6 build, and its digest? | `GET /api/games/<id>` → `game.variants.esp32c6.sha256`, `.size` |
| The bytes | `GET /api/games/<id>/download?architecture=esp32c6&version=<v>` |
| Cartridge contract | `game.metadata` (ABI) and the `PRG2` header in the bytes |

The **Install on a PRG32 over USB** panel on `templates/game.html`
(`static/js/usb_install.js`) implements this specification; its user guide
is the Store's `docs/usb_install.md`:

1. Show the action only when `'serial' in navigator`, `window.isSecureContext`
   and `game.variants.esp32c6` exist; otherwise explain which condition is
   missing.
2. Let the user choose a slot from `cart0` up to HELLO's `slots` count
   (`cart7`; `cart31` on the ESP32-P4) and `store` or `run`, and require an
   explicit "replace what is in this slot" confirmation. Do not offer `debug`
   or `performance` in the Store.
3. On click: request the port (step order matters, because the user gesture
   must reach `requestPort`), then download the variant from the same origin,
   compute SHA-256 with `crypto.subtle.digest` and compare it with
   `variants.esp32c6.sha256`, and check the `PRG2` magic and `size`.
4. Deploy with the client above and show `received / total` progress.
5. Count the installation through the normal download endpoint (it already
   calls `record_download`); add no new tracking.
6. Serve `static/js/prg32_usb_protocol.js`, the identical copy of the
   Construction-Kit client. Load no CDN code.
7. Exclude the download URL from the service worker cache so a stale cartridge
   is never installed.

The on-device Store browser (setup → BROWSE STORE) is unchanged: it downloads
over Wi-Fi with HTTP and writes the slot with the same stream functions.

## Testing

- **Host unit tests.** The SDK's protocol tests in
  [`tests/test_usb_protocol.py`](../../tests/test_usb_protocol.py) use an
  in-memory fake device for progress, resend, refusal and performance restart.
  The web client has the same tests under Node with
  `tests/js/fake_prg32_serial.js`, a pretend PRG32 behind Web Serial that both
  web applications also inject into Chromium for their page tests.
- **Hardware.** Browsers cannot open QEMU's TCP serial port, so a browser
  deployment must be checked on an ESP32-C6. The Construction-Kit's
  `tools/usb_device_check.mjs` runs the browser module itself on a real port
  under Node, because a browser needs a person to pick the port. Before release, deploy DeviceDemo
  with `store` and `run`, unplug the cable once during a transfer (the console
  must show UPLOAD TIMED OUT within 10 s and return to setup), and confirm that
  merely connecting does not restart a running cartridge.
- **Protocol logic without a browser.** Run the same sequence with the SDK
  against QEMU (`--port socket://127.0.0.1:5555`) or hardware; both use the
  same firmware receiver.

## Firmware flashing

Both web applications also flash the resident firmware itself from a
[firmware release](../usage/firmware_releases.md): browse the releases, pick a
release and a pin profile, download, and write it over Web Serial. This is a
different conversation from cartridge deployment: the page talks to the chip's
ROM bootloader with Espressif's `esptool-js`, not to the PRG32 firmware with
`prg32-io-1.0`, so the console's cartridges are not involved.

Contract, shared with `tools/prg32_flash_release.py`:

- Read `prg32-firmware.json` (`prg32-firmware-release-1.0`, the ESP32-C6
  profiles), or, to offer the ESP32-P4 too, `prg32-firmware-1.1.json`
  ([format 1.1](../usage/firmware_releases.md#manifest-format-prg32-firmware-release-11),
  since `v1.9.0`), and follow its
  [host rules](../usage/firmware_releases.md#manifest-format-prg32-firmware-release-10):
  verify every part's SHA-256, write each part at its offset only, never erase
  the `preserves` partitions without an explicit full-erase choice, and show the
  profile `warning` (pcb1) before writing.
- GitHub release downloads do not carry CORS headers, so the browser cannot
  read them from another origin. The server fetches the GitHub releases API
  (`/repos/riscv-prg32/PRG32/releases`), keeps the releases with a
  `prg32-firmware-1.1.json` or `prg32-firmware.json` asset (reading the 1.1
  one first), and caches and serves the manifest and parts
  from its own origin. A server can also be pointed at a local folder for
  offline classrooms.
- Offer each chip its own USB device in the browser's port chooser: the
  ESP32-C6's USB Serial/JTAG (VID `0x303A`, PID `0x1001`), and for the
  ESP32-P4 DEV-KIT its WCH CH343 USB-UART bridge (VID `0x1A86`, PID
  `0x55D3`, the IDs `python3 -m prg32 esp32p4 ports` marks). Check the chip
  `esptool-js` reports against the profile's `chip` before writing.
- Write with the flash settings `keep`: each release bootloader already
  carries its profile's `flash` settings, and the bytes written must be the
  bytes whose SHA-256 was checked. `esptool-js` maps `80m` to `0xF` for every
  chip, which rewrites an ESP32-C6 bootloader header (found on a breadboard1
  board, 2026-11-07).
- Open the port through `esptool-js`'s own reset sequence. Do not toggle DTR
  and RTS one at a time from page code
  ([modem-control lines](usb_protocol.md#modem-control-lines)).
- Close any `prg32-io-1.0` session on the same port before flashing; only one
  page can hold the port.
- After flashing, a HELLO over `prg32-io-1.0` confirms the new `firmware`
  version. Tell the user to press RESET once if HELLO does not answer.
- Profiles are named by [profile ID](../usage/profiles.md#profile-ids) in
  releases made after 2026-12-17, and by their former names before
  (`breadboard1`, `p4devkit1_ili9341`, ...). Match a remembered or linked
  profile through both names, as `PROFILE_NAME_GROUPS` in
  `tools/prg32_flash_release.py` does. Before writing, a page may read HELLO's
  `profile` (firmware after 2026-12-17) and warn when the board runs another
  profile's firmware; after writing, HELLO's `profile` confirms the ID.

| Application | Firmware flashing state (2026-12-07) |
|---|---|
| PRG32-Construction-Kit | Implemented on branch `firmware/web-flashing` (DEP-05; a breadboard1 ESP32-C6 flashed with `v1.8.0` from Chrome on 2026-11-07). Format 1.1 and the ESP32-P4 added on that branch on 2026-12-07 (commit `ccb7c89`; the branch is not merged into the Kit's `development` yet): the real `v1.9.0` release listed with its five profiles and every part verified by the server; the ESP32-P4 page flow tested in Chromium with a pretend board and esptool-js (CH343 offered, bootloader at 0x2000, a C6 board refused). See its `docs/firmware.md` |
| CartridgeStore | Implemented on `development` (**Firmware** page, `cartridge_store/firmware.py`, `static/js/firmware_flash.js`, vendored `esptool-js` 0.6.1; see its `docs/firmware_flashing.md`). Format 1.1 and the ESP32-P4 added on 2026-12-07 (commit `6adaf5d`), with the flash settings written as `keep` instead of the manifest's: the real `v1.9.0` release listed with its five profiles and every part verified; in Chrome with a fake port, the page offered the CH343 for `p4devkit1` and verified its parts in the browser |
| Both | No board has been written from either page with format 1.1 or on an ESP32-P4: Chrome's port chooser needs a person |
| Both, PRG32-Qt, browser client | Open follow-ups from the profile IDs (2026-12-17; those repositories are not changed here): show the profile IDs of new releases and still find a profile chosen by its former name; read HELLO's `profile` and compare it with the chosen profile before flashing; PRG32-Qt reports `profile` in its own HELLO as `qemu`-like hosts do (an absent field stays valid) |

## Constants that must match

| Constant | Value | Defined in |
|---|---|---|
| Magic | `PRG32IO\0` | [usb_protocol.md](usb_protocol.md#frame-header) |
| Protocol string | `prg32-io-1.0` | HELLO response |
| Maximum payload | 16384 bytes | HELLO `max_payload` |
| Maximum chunk | 4096 bytes | HELLO `max_chunk` |
| Slots | `cart0`–`cart7`, 128 KiB each; `cart0`–`cart31` on the ESP32-P4 | [`profiles/partitions_prg32.csv`](../../profiles/partitions_prg32.csv), [`partitions_prg32_p4.csv`](../../profiles/partitions_prg32_p4.csv), HELLO `slots` |
| Architecture string | `esp32c6` | [CartridgeStore consistency](../agents/cartridge_store_consistency.md) |
| USB IDs | VID `0x303A`, PID `0x1001` | Espressif USB Serial/JTAG |
