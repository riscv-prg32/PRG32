# PRG32 Web API Reference

This document describes the HTTP and discovery APIs used around PRG32:

- the board-local API exposed by PRG32 firmware;
- the external ScoreServer API used for classroom scoreboards;
- the external MetricsServer API used for performance studies;
- the companion CartridgeStore API used to publish, browse, and download
  cartridge bundles.

The APIs are intentionally small and readable. They are suitable for classroom
experiments with `curl`, Python, or simple JavaScript clients.

## PRG32-QT Optional Debugger API

PRG32-QT extends the common device API with an optional host-side RV32IMAC
debugger. This route is not implemented by the constrained ESP32-C6 firmware;
clients must discover it from `GET /api` before offering debugger controls.

```http
GET /api/debug?address=0x40800000&length=128
POST /api/debug
Content-Type: application/json
```

The GET response includes enabled/running/paused state, the update/draw phase,
playback speed, PC, all 32 integer registers, highlighted disassembly, and up to
1024 bytes of bounded guest memory. POST accepts these command objects:

```json
{"command":"enable","enabled":true}
{"command":"pause"}
{"command":"step"}
{"command":"resume"}
{"command":"speed","speed":0.25}
```

Supported playback multipliers are `0.1`, `0.25`, `0.5`, `1`, `2`, and `4`.
One step retires one guest instruction; resume completes a partially stepped
update/draw cycle before continuous frames continue. The desktop panel also
offers non-executing jumps to the cartridge header's init, update, and draw
entry offsets.

Use the unified SDK client against a discovered PRG32-QT URL:

```bash
python3 -m prg32 debug enable --url http://prg32-host.local:8080
python3 -m prg32 debug pause --url http://prg32-host.local:8080
python3 -m prg32 debug step --url http://prg32-host.local:8080
python3 -m prg32 debug speed --speed 0.25 --url http://prg32-host.local:8080
python3 -m prg32 debug state --url http://prg32-host.local:8080
python3 -m prg32 debug resume --url http://prg32-host.local:8080
```

Python applications can import `debugger_request` from `prg32.debug` to use
the same JSON contract without invoking the CLI.

## Common Conventions

Use plain HTTP on classroom networks unless a reverse proxy adds HTTPS.

| Value | Meaning |
|---|---|
| Board access point URL | `http://192.168.4.1` |
| CartridgeStore default URL | `http://<host>:5080` |
| ScoreServer default URL | `http://<host>:5000` |
| MetricsServer default URL | `http://<host>:8080` |
| JSON content type | `application/json` |
| Cartridge content type | `application/octet-stream` |
| Bundle upload content type | `multipart/form-data` |

Most JSON endpoints return a `2xx` status for success and a `4xx` or `5xx`
status with a short text or JSON body for errors. Firmware endpoints keep error
bodies compact because they run on constrained hardware.

Firmware handlers pass ESP-IDF's `httpd_err_code_t` names (such as
`HTTPD_400_BAD_REQUEST`), never a bare number: the server answers a number it
does not know with 500. Before 2026-12-05 every refusal except
[`POST /api/key`](#controller-keys) reached hosts as 500 for that reason;
`tests/test_http_status_codes.py` keeps bare numbers out.

## Board-Local Firmware API

The board API is served by the PRG32 firmware when Wi-Fi support is enabled.
It is used by host tools, labs, and setup workflows.

Enable Wi-Fi features through project configuration (`idf.py menuconfig -> PRG32 framework -> PRG32 Firmware Features`):

- **Enable Game Upload (SoftAP + HTTP)**
- **Enable Wi-Fi Scores API**
- **Wi-Fi SSID / Password** (under Wi-Fi Configuration)

The board can also run as an access point. In that mode the usual URL is:

```text
http://192.168.4.1
```

### List Device Endpoints

```http
GET /api
GET /api/
```

Returns a compact JSON index of the board-local device API. This endpoint is the
first endpoint clients should call when discovering what the running firmware
can serve.

Example:

```bash
curl http://192.168.4.1/api
```

Response:

```json
{
  "ok": true,
  "service": "PRG32",
  "endpoints": [
    {"method":"GET","path":"/api","available":true},
    {"method":"GET","path":"/api/runtime","available":true},
    {"method":"GET","path":"/api/games","available":true},
    {"method":"POST","path":"/api/games","available":true},
    {"method":"POST","path":"/api/games/select","available":true},
    {"method":"GET","path":"/api/screenshot.bmp","available":true},
    {"method":"GET","path":"/api/performance.json","available":true},
    {"method":"GET","path":"/api/scores","available":false},
    {"method":"POST","path":"/api/scores","available":false},
    {"method":"GET","path":"/api/memory","available":true},
    {"method":"POST","path":"/api/audio/selftest","available":true},
    {"method":"POST","path":"/api/audio/stress","available":true},
    {"method":"GET","path":"/api/audio/stress","available":true},
    {"method":"POST","path":"/api/key","available":true},
    {"method":"POST","path":"/api/type","available":true},
    {"method":"GET","path":"/api/saves","available":true},
    {"method":"GET","path":"/api/saves/export","available":true},
    {"method":"POST","path":"/api/saves/import","available":true},
    {"method":"POST","path":"/api/saves/delete","available":true},
    {"method":"GET","path":"/api/input/latency","available":true},
    {"method":"GET","path":"/api/sd","available":true},
    {"method":"POST","path":"/api/sd","available":true}
  ]
}
```

Expected behavior:

- `/api` and `/api/` return the same shape;
- endpoints compiled into the firmware are always listed consistently;
- `available:false` means the route exists in the API model but the current
  build/configuration does not serve it, for example score routes when
  `PRG32_WIFI_SCORES_ENABLE` is disabled, or `/api/sd` on a build without a
  [microSD card](#microsd-card) slot.

### Get Runtime Information

```http
GET /api/runtime
```

Returns firmware metadata, cartridge ABI information, diagnostic state, the
currently selected cartridge, and import addresses used by the host cartridge
builder.

Example:

```bash
curl http://192.168.4.1/api/runtime
```

Typical response fields:

```json
{
  "name": "PRG32",
  "firmware_version": "1.0.0",
  "cart_magic": "PRG32CART",
  "cart_abi_major": 1,
  "cart_abi_minor": 1,
  "cart_abi_hash": 3117075842,
  "cart_abi_features": 511,
  "cart_load_addr": 1107296256,
  "cart_max_size": 131072,
  "cart_ram_size": 131072,
  "cart_loaded": true,
  "qemu": false,
  "uptime_ms": 754210,
  "reset_reason": "POWERON",
  "heap_free": 105344,
  "heap_min": 86372,
  "psram_size": 0,
  "psram_free": 0,
  "cart": {
    "name": "pong",
    "loaded": true,
    "stored": true,
    "code_size": 12480,
    "mem_size": 2048,
    "audio_size": 0,
    "flags": 0,
    "audio": false,
    "multiplayer": false,
    "generation": 3
  },
  "diag": {
    "frame_count": 1294,
    "input_state": 0
  },
  "audio": {
    "running": true,
    "engine_rate": 22050,
    "output_rate": 22050,
    "engine_frames": 1984896,
    "output_buffers": 15507,
    "underruns": 0,
    "voices_stolen": 0,
    "voices_overridden": 0,
    "notes_dropped": 0,
    "scheduled_late": 0,
    "scheduled_refused": 0,
    "voices": 8,
    "reserve_refused": 0,
    "mod_position": -1,
    "render_us": 968036,
    "render_max_us": 1953,
    "task_core": -1,
    "mix_mode": 0,
    "stale_handles": 0,
    "output_gap_max_us": 6012,
    "output_starved": 0,
    "output_starved_us": 0
  }
}
```

The `audio` fields from `voices_stolen` to `scheduled_refused` count the running cartridge's
[lost voices](audio_engine.md#buses-and-lost-voices) since it was loaded
(Phase D increment 6): voices stolen, overridden, and dropped, then
[scheduled calls](audio_engine.md#scheduled-commands) queued late and refused
by a full queue (increment 7). `voices` is the firmware's voice count (8, or
32 on the ESP32-P4), and `reserve_refused` counts the starts refused to keep
the other bus's [reserve](audio_engine.md#voices-and-reserves) (increment 8).
`mod_position` is `order x 256 + row` of the playing
[MOD](audio_engine.md#mod-playback), or -1 when none plays (increment 9).
`render_us` is the time in microseconds the audio task spent rendering output
buffers since boot (32-bit, it wraps every 71.6 minutes: take the difference of
two reads modulo 2^32 over the time between them for its share of a core),
`render_max_us` its longest single buffer, and `task_core` the core it is pinned
to, -1 on single-core chips ([audio task core](audio_engine.md#audio-task-core),
increment 11). QEMU reports 0 for both times. `mix_mode` is the running
cartridge's [channel mix](audio_engine.md#channel-mix-per-bus): 0 shared, 1 one
mix per bus (increment 13). `stale_handles` counts the running cartridge's
[voice handle](audio_engine.md#voice-handles) calls that found their sound
ended or replaced (increment 14). `output_gap_max_us`, `output_starved` and
`output_starved_us` are the [output gaps](audio_engine.md#output-gaps) since
the output started (Phase F increments 4 and 5): the longest time between two
buffers written to I2S, the writes that found the queued sound run out, and
how long old sound played in all; 0 on QEMU.

`uptime_ms` is the time since the firmware started (32-bit, it wraps after
49.7 days), `heap_free` the free heap in bytes now, and `heap_min` the least
free heap since boot (Phase D increment 18). Both count internal SRAM only:
`psram_size` and `psram_free` (2026-12-13) give the PSRAM heap of a build
that has one (the ESP32-P4), 0 and 0 otherwise
([external RAM](platform_port.md#external-ram-psram)). The
[soak test](audio_engine.md#board-soak-test) reads them to see a restart
(uptime going back), a leak, or the heap running low; firmware before
increment 18 does not send them. `reset_reason` (Phase F increment 14) says
why the chip last started, as named by the
[platform primitive](platform_port.md) `prg32_port_reset_reason()`:
`POWERON` (power on, or the reset line, which flashing pulls), `SW` (the
firmware restarted itself, such as the A+B+DOWN hotkey), `PANIC`, `INT_WDT`,
`TASK_WDT`, `WDT`, `BROWNOUT`, and the other ESP-IDF reasons, or `UNKNOWN`.
`save-wear` and `soak` print it when the board restarted during a run.

Expected behavior:

- runtime returns a compact single `application/json` response with firmware,
  cartridge, display-backend, and diagnostic status;
- `cart_abi_hash` and `cart_abi_features` let host tools reject incompatible
  portable cartridges before upload;
- runtime does not include the full cartridge import-address table, because that
  table is too large for a reliable board-local status response while Wi-Fi and
  display services are active;
- `cart_loaded` is `false` when no cartridge is active.
- `qemu` is `true` for QEMU RGB builds and `false` for physical ESP32-C6
  builds.
- `audio` (since Phase D increment 2) reports the engine and output sample
  rates, the engine frames rendered since the audio started, and, on a board,
  the buffers written to I2S and the underruns (DMA buffers played again
  because the audio task was late); QEMU reports 0 for the last two. See the
  [output stage](audio_engine.md#output-stage).

Main use cases:

- verify that the board is reachable;
- inspect the active cartridge;
- build a cartridge against the exact resident firmware ABI.

### List Cartridge Slots

```http
GET /api/games
```

Returns one object for each cartridge slot.

Example:

```bash
curl http://192.168.4.1/api/games
```

Response:

```json
[
  {
    "slot": "cart0",
    "name": "pong",
    "loaded": true,
    "stored": true,
    "code_size": 12480,
    "mem_size": 2048,
    "audio_size": 0,
    "flags": 0,
    "audio": false,
    "multiplayer": false,
    "generation": 3
  },
  {
    "slot": "cart1",
    "name": "",
    "loaded": false,
    "stored": false,
    "code_size": 0,
    "mem_size": 0,
    "audio_size": 0,
    "flags": 0,
    "audio": false,
    "multiplayer": false,
    "generation": 0
  }
]
```

### Upload A Cartridge

```http
POST /api/games?slot=<slot>
Content-Type: application/octet-stream

<raw .prg32 image>
```

Parameters:

| Parameter | Required | Meaning |
|---|---:|---|
| `slot` | no | Cartridge slot name from `cart0` through `cart7` (`cart31` on the ESP32-P4, [cartridge slots](cartridges.md#cartridge-slots)); defaults to `cart0` |

Example with the host tool:

```bash
python3 -m prg32 upload build/pong.prg32 \
  --url http://192.168.4.1 \
  --slot cart0
```

Example with `curl`:

```bash
curl -X POST 'http://192.168.4.1/api/games?slot=cart0' \
  -H 'Content-Type: application/octet-stream' \
  --data-binary @build/pong.prg32
```

Success response:

```json
{
  "ok": true,
  "slot": "cart0",
  "stored": true,
  "loaded": true,
  "name": "pong",
  "code_size": 12480
}
```

Expected behavior:

- upload is accepted only when `PRG32_GAME_UPLOAD_ENABLE` is enabled;
- validates and stores the cartridge without starting it;
- the request body must fit in the 128 KiB cartridge package limit; it is
  streamed to flash in 4 KiB chunks, and an image that fails validation after
  the slot was erased leaves the slot erased;
- invalid cartridge images return `400` with the cartridge validation error;
- disabled upload support returns `403`.

Main use cases:

- upload a lab cartridge without reflashing the resident firmware;
- replace a slot during development;
- stage a cartridge downloaded from CartridgeStore.

### Select A Cartridge Slot

```http
POST /api/games/select?slot=<slot>
```

Parameters:

| Parameter | Required | Meaning |
|---|---:|---|
| `slot` | no | Cartridge slot name; defaults to `cart0` |

Example:

```bash
curl -X POST 'http://192.168.4.1/api/games/select?slot=cart1'
```

Success response:

```json
{"ok":true,"slot":"cart1"}
```

Expected behavior:

- the selected slot becomes the active cartridge;
- when the setup menu is open, a successful remote selection closes it so the
  resident main loop can initialize and execute the cartridge;
- invalid or empty slots are refused with the cartridge error message (status
  400).

### Capture A Screenshot

```http
GET /api/screenshot.bmp
```

Returns the current 320x240 PRG32 framebuffer as a 24-bit BMP image. This
captures the full physical screen, including splash/setup screens, the centered
320x200 game viewport, and the upper/lower status bands.

Example:

```bash
curl http://192.168.4.1/api/screenshot.bmp --output screenshot.bmp
```

Expected behavior:

- the firmware snapshots the current framebuffer without forcing a display
  flush from the HTTP request;
- the response uses `image/bmp`;
- the response includes a fixed `Content-Length`;
- the bitmap is encoded as a conventional 24-bit BMP for broad client
  compatibility;
- the BMP is generated from the same normalized RGB565 snapshot path used by
  the ILI9341 hardware backend and the QEMU RGB backend; hardware game pixels
  are expanded from the indexed framebuffer when the row is captured;
- the response is marked `Cache-Control: no-store`;
- the firmware builds and sends the bitmap one row at a time (960 bytes per
  send call), so the image needs no full-frame buffer; on the single-core
  ESP32-C6 every screenshot still takes about half a second of the main loop's
  time ([screenshot load](audio_engine.md#screenshot-load-on-the-esp32-c6));
- screenshot transfer is larger than JSON endpoints, so clients should use a
  timeout of at least 30 seconds on weak Wi-Fi links.

Main use cases:

- collect screenshots for lab reports;
- inspect QEMU or hardware output from a script;
- compare visual regressions in simple tests.

### Download Performance Results

```http
GET /api/performance.json
```

Returns the latest performance-cartridge result. The endpoint streams JSON
chunks so the firmware does not need to allocate a second full copy of the data.

Example:

```bash
curl http://192.168.4.1/api/performance.json \
  --output prg32_performance.json
```

Expected behavior:

- returns the most recent in-RAM performance-cartridge result;
- includes `color_modes` and mode-tagged screen summaries;
- reports `screen_count: 5` for workloads and `result_count: 10` for
  workload/mode combinations;
- retains established timing, heap, and summary fields; compact schema version
  2 leaves `samples`, `aggregate_windows`, and `comparisons` empty;
- rebooting the board or QEMU clears the stored result;
- read the [Performance Test Guide](/docs/performance_test.md) for execution and
  interpretation, and [Metrics API](/docs/measurement/metrics_api.md) for the
  complete field reference.

### Audio Self-Test

```http
POST /api/audio/selftest
```

Added on 2026-12-05 (Phase D increment 15). The firmware renders the audio
engine's self-test scenarios and replies with each output's SHA-256, which
`python3 -m prg32 esp32c6 audio-selftest --url http://<board>` (or `esp32p4`)
compares with the golden vectors
([board PCM self-test](audio_engine.md#board-pcm-self-test)). The request
body is ignored. The reply is the JSON of the device protocol's
[AUDIO_SELFTEST](usb_protocol.md#audio-self-test): one entry of `outputs` per
output (37 since Phase D increment 19, 39 on the 32-voice ESP32-P4 build; 35 and 37
since increment 16), with
`file`, `bytes`, `sha256` and `render_us`, and `render_us` and `stack_free`
for the whole run.

Expected behavior:

- the reply comes when the run ends, after seconds; the console plays
  silence meanwhile, and every other audio call waits;
- `{"ok":false,"error":"a cartridge is running: stop it before the audio self-test"}`
  while a cartridge runs; the other errors are those of AUDIO_SELFTEST;
- the engine's state before the run (the sound playing, the counters in
  `/api/runtime`) is restored afterwards; `/api/runtime` read during the run
  shows the scenarios' state.
- refused with `an audio stress run is active: stop it before the audio
  self-test` while an [audio stress run](#audio-stress-test) is active
  (since Phase D increment 17).

### Audio Stress Test

```http
POST /api/audio/stress
GET /api/audio/stress
```

Added on 2026-12-05 (Phase D increment 17). `POST` with `{"seconds":n}`
(1 to 600; an empty body: 60) starts the audio stress test and answers at
once; `POST` with `{"stop":true}` stops a run early; `GET` reads the current
or last run. A firmware task drives the engine as hard as a cartridge could
while the audio task plays, and the reply reports underruns, the longest
buffer, the audio task's CPU time, the stacks and the heap
([board stress test](audio_engine.md#board-stress-test)). The reply is the
JSON of the device protocol's [AUDIO_STRESS](usb_protocol.md#audio-stress-test).
`python3 -m prg32 esp32c6 audio-stress --url http://<board>` (or `esp32p4`)
polls it and checks the limits; `--load-url http://<board>` loads the HTTP
server with screenshot requests meanwhile.

Expected behavior:

- `{"ok":false,"error":"a cartridge is running: stop it before the audio stress test"}`
  while a cartridge runs; `seconds must be 1 to 600`, and the other errors of
  AUDIO_STRESS; status 400 with a text body for a body that is not JSON or
  longer than 95 bytes;
- the console plays the workload's notes, samples and MOD song for the whole
  run;
- the engine's state before the run (the sound playing, the counters in
  `/api/runtime`) comes back at the end; `/api/runtime` read during the run
  shows the workload's counters;
- loading a cartridge ends the run as `aborted`.

### Controller Keys

```http
POST /api/key
```

Added on 2026-12-05 (Phase D increment 18). Presses or releases controller
keys on the running device, as the device protocol's
[KEY message](usb_protocol.md#key-messages) does, for a host that reaches the
board only over the network: the [soak test](audio_engine.md#board-soak-test)
uses it. The body is the KEY message's JSON, and the firmware parses both
with the same code (`components/prg32/prg32_key_request.c`), so the fields,
the hold rule and the errors are the same.

```bash
curl -X POST -d '{"action":"press","keys":["UP","A"],"hold_ms":200}' http://<board>/api/key
```

Success response, the remote keys still down:

```json
{"ok":true,"active":["UP","A"]}
```

Expected behavior:

- every press is released by the firmware after `hold_ms` (1 to 60000, 200
  when missing) and once the game has read it; `{"action":"release"}` with no
  `keys` releases all remote keys;
- a refused request is status 400 with the error text and changes no key:
  `invalid key request`, `invalid key action`, `keys must be an array`,
  `unknown key NAME`, `missing keys`, `invalid hold_ms`, `key request too long`
  (191 bytes at most);
- unlike the KEY message, it is not refused while a cartridge upload over the
  device protocol is in progress: the press waits for the next input read.

### Typed Text

```http
POST /api/type
```

Added on 2026-12-06 (Phase E increment 9). It types text for
[`prg32_read_key()`](abi.md#typed-keys) on the running device, the same way
the device protocol's [TYPE message](usb_protocol.md#type-messages) does. It
is for a host that reaches the board only over the network, such as a
browser page or `prg32 esp32p4 type --url http://<board> "hello"`. The body
is the TYPE message's JSON, and the firmware parses both with the same code
(`prg32_type_request_apply()` in `components/prg32/prg32_key_request.c`). So
the characters, the 32-character limit, the whole-or-nothing rule and the
errors are the same. It presses no button.

```bash
curl -X POST -d '{"text":"hello\n"}' http://<board>/api/type
```

Success response, the characters typed and the keys now waiting:

```json
{"ok":true,"typed":6,"pending":6}
```

Expected behavior:

- a refused request is status 400 with the error text and types nothing:
  `invalid type request`, `missing text`, `text too long`,
  `cannot type character 0xNN`, `typed keys not read yet`, and
  `type request too long` (a body of 224 bytes or more, room for 32
  characters written as `\u` escapes);
- `typed keys not read yet` means the queue has too little room: send the
  same text again once the cartridge has read its keys. The `--url` option of
  `type` does this, for up to `--wait` seconds without progress;
- unlike the TYPE message, it is not refused while a cartridge upload over
  the device protocol is in progress;
- the HTTP server must be running: on a board, it runs once the board has
  booted into setup or opened its Wi-Fi or Store menu, or when
  `CONFIG_PRG32_WIFI_SCORES_ENABLE` is set. QEMU starts none outside
  multiplayer and setup, so use the TYPE message there.

### Saves

```http
GET /api/saves
GET /api/saves/export?app=<identity>&slot=<0-8>
POST /api/saves/import
POST /api/saves/delete?app=<identity>&slot=<0-8>
```

`export` and `delete` were added on 2026-12-06 (Phase E increment 10), the
list and `import` the same day (Phase F increment 3). They list, read,
store, and delete cartridge saves, the same way the device protocol's
[save messages](usb_protocol.md#save-messages) do. Both call the firmware's
save host functions (`prg32_save_host_export()` and
`prg32_save_host_delete()` in `components/prg32/prg32_save_host.h`), so
identities, slots and the container are the same. `app` is the
[application identity](save_abi.md#application-identity) with its URL escapes (`name%3Ainput-trace`
for `name:input-trace`); `slot` is the save slot, 0 to 8. A host that reaches
the board only over the network uses them, as
[`input-trace --url`](input_trace.md#over-http) and the `save-*` commands
with `--url` ([tooling](../usage/tooling.md)) do.

```bash
curl "http://<board>/api/saves"
curl -o trace.prg32sav "http://<board>/api/saves/export?app=name%3Ainput-trace&slot=0"
curl --data-binary @trace.prg32sav -H "Content-Type: application/octet-stream" "http://<board>/api/saves/import"
curl -X POST "http://<board>/api/saves/delete?app=name%3Ainput-trace&slot=0"
```

The list is the device protocol's SAVE_LIST reply in one piece, every save at
once, with the [store counters](save_abi.md#store-counters) in `store`:

```json
{"ok":true,"count":1,"capacity":262112,"used":116,"slots":9,"max_size":16384,
 "app_quota":65536,"store":{"bank":0,"generation":1,"bank_size":262144,
 "bank_end":148,"dirty":false,"mounts":1,"mount_us":34876,"formats":1,
 "appends":1,"append_last_us":1270,"append_max_us":1270,"compactions":0,
 "compact_last_us":0,"compact_max_us":0,"erase_last_us":34366,
 "erase_max_us":34366,"copied_last":0,"failures":0,"skipped":0,"busy":0,
 "full_deletes":0},
 "saves":[{"app":"name:SaveDataC","slot":0,"size":4,"schema":1,"sequence":1,
 "timestamp":0}]}
```

`import` takes one whole `.prg32sav` container as the body (112 to 16,496
bytes) and stores it as SAVE_IMPORT does: checked whole in RAM before any
flash operation, then the quota, room, and commit of a cartridge's write
([export and import](save_abi.md#export-and-import)). It answers with the
stored save, whose `sequence` is the console's own:

```json
{"ok":true,"saved":{"app":"name:SaveDataC","slot":0,"size":4,"schema":1,"sequence":1,"timestamp":0}}
```

`export` answers with the whole `.prg32sav` container
(`application/octet-stream`), the bytes `save-export` writes. `delete`
answers:

```json
{"ok":true,"deleted":true}
```

`"deleted":false` means there was no such save.

Expected behavior:

- 400 `invalid save request`: `app` or `slot` missing, `app` empty, too long
  or with a malformed escape, or `slot` not a number from 0 to 8;
- 404 `save not found`: no save for that identity and slot;
- 500 `save changed during export`: the cartridge wrote the save twice while
  it was being read (a save rewritten once is read again);
- 500 `save storage error`: the save store failed;
- `import`: 400 `save container size out of range` (a body under 112 or over
  16,496 bytes), 400 with the reason the container was refused (the same
  texts as SAVE_IMPORT: `save CRC mismatch`, `save length does not match the
  container`, `not a .prg32sav container`, ...), 400 `save quota exceeded`,
  400 `save storage full`; a write that compacts first answers after the
  erase (about a second; allow 30 s);
- the HTTP server runs as for [typed text](#typed-text).

### Input Latency

```http
GET /api/input/latency
```

Added on 2026-12-06 (Phase E increment 4). USB HID input timing on the
ESP32-P4 since boot, for `prg32 esp32p4 input-latency`; what each histogram
measures is in [USB keyboards and mice: input latency](../hardware/usb_keyboard_mouse.md#input-latency).
Other targets have no USB HID and answer `{"usb_hid":false}`.

```json
{"usb_hid":true,"devices":3,"max_devices":3,"reports":5120,"changes":2210,
 "decode":{"bucket_us":5,"count":5120,"overflow":0,"max_us":41,"total_us":61440,
           "p50_us":9,"p95_us":19,"buckets":[[1,2400],[2,2550],[3,170]]},
 "read":{"bucket_us":250,"count":1980,"overflow":0,"max_us":16210,...},
 "interval":{"bucket_us":125,"count":5110,"overflow":12,"max_us":2900400,...}}
```

- `devices`: HID interfaces open now (a wireless receiver can open several);
  `max_devices`: the most open at once since boot; `reports`: input reports
  received; `changes`: those that changed the input register.
- Since Phase E increment 11, for [hotplug](../hardware/usb_keyboard_mouse.md#hotplug):
  `connects` interfaces started, `disconnects` disconnections, `ignored`
  interfaces left out because four were open, `failed` opens or starts that
  failed, all since boot; `interfaces` the open ones, each
  `{"address":9,"interface":0,"controller":true,"keyboard":false,"mouse":false}`
  (the USB address changes when a device is plugged in again).
- Since 2026-12-07, for [transfer errors](../hardware/usb_keyboard_mouse.md#transfer-errors):
  `transfer_errors` errors reported by the HID driver, `restarts` interfaces
  brought back after one, `lost_events` messages to the opening task lost to
  a full queue, all since boot.
- Each histogram: `bucket_us` the bucket width, `buckets` the non-empty
  buckets as `[index, count]` (index `i` holds `i * bucket_us` up to
  `(i + 1) * bucket_us - 1`), `overflow` the times past the last of 128
  buckets, `count`, `max_us`, `total_us`, and `p50_us`, `p95_us` at bucket
  resolution. Counts never decrease, so a client subtracts two readings to
  see a window.

### microSD Card

```http
GET /api/sd
POST /api/sd?action=mount
POST /api/sd?action=unmount
POST /api/sd?action=run&file=snake.prg32
POST /api/sd?action=copy&file=snake.prg32&slot=3
POST /api/sd?action=delete&file=snake.prg32
POST /api/sd?action=upload&file=snake.prg32     (body: the .prg32 image)
```

Added on 2026-12-13 for the [microSD card](../hardware/sd_card.md) of the
ESP32-P4. `file` is a file of `PRG32/CARTS` on the card, at most 63
characters, percent-encoded like `app` in [Saves](#saves). `GET` answers:

```json
{"built":true,"mounted":true,"status":"READY","error":"ok",
 "total_bytes":15923150848,"free_bytes":15903703040,
 "carts":[{"file":"snake.prg32","size":48212}]}
```

- `built`: the firmware has a card slot (`false` on the ESP32-C6 and QEMU,
  where every `POST` answers 404).
- `status`: `READY`, `NO CARD`, `NOT FAT` (a card without a FAT file system:
  format it on a computer), `POWER` (the card's power could not be switched
  on), or `NOT BUILT`; `error` the last card error.
- `carts`: up to 64 cartridges, in the card's order.

A `POST` that works answers `{"ok":true,"action":"copy","status":"READY"}`.

- `run` reads the file into memory and runs it, like A in setup's MICROSD
  CARD; `copy` writes it into flash slot `slot` (0 to 7), replacing what the
  slot held; `delete` deletes it.
- `upload` writes the body to the card as `file`, after the same checks as a
  [cartridge upload](#upload-a-cartridge) (at most
  `PRG32_CART_MAX_SIZE` bytes). The card keeps the old file if the upload
  fails.
- 400 with the reason: `action missing`, `unknown action`, `file missing or
  too long`, `invalid cartridge slot`, or the card's error (`no card`, `no
  such cartridge file`, `card is full`, `card write failed`, a cartridge
  check, ...).

These requests have no client command yet; `curl -X POST` works:

```bash
curl -X POST "http://192.168.4.1/api/sd?action=copy&file=snake.prg32&slot=3"
curl -X POST --data-binary @build/snake.prg32 \
  "http://192.168.4.1/api/sd?action=upload&file=snake.prg32"
```

## Score API

Please refer to the [Score API](/docs/cartridge_store/score_api.md) for full documentation on local and ScoreServer leaderboards.

## CartridgeStore Discovery API

CartridgeStore is the companion catalog service for PRG32 cartridges:

```text
https://github.com/riscv-prg32/CartridgeStore
```

Canonical discovery constants:

| Constant | Value |
|---|---|
| mDNS service type | `_prg32store._tcp` |
| mDNS default port | `5080` |
| Discovery ABI | `prg32-store-discovery-1.0` |

### mDNS Discovery

CartridgeStore advertises `_prg32store._tcp.local` on port `5080` by default.
Physical ESP32-C6 firmware can discover this service on the local network.
QEMU builds cannot use mDNS through the virtual network and should use a
configured URL.

Host-side example:

```bash
python3 -m prg32 store-discover
```

### Well-Known Discovery Document

```http
GET /.well-known/prg32-store.json
```

Response:

```json
{
  "abi": "prg32-store-discovery-1.0",
  "name": "PRG32 Cartridge Store",
  "api": "http://192.168.1.42:5080/api",
  "web": "http://192.168.1.42:5080/",
  "version": "1.0.0"
}
```

Expected behavior:

- clients must verify the `abi` value before treating a server as compatible;
- firmware setup saves the chosen base URL in NVS;
- runtime URL priority is saved NVS value, then `CONFIG_PRG32_STORE_URL`, then
  mDNS discovery.

## CartridgeStore Catalog API

The store API works with architecture-specific cartridge artifacts.

Canonical architecture strings:

| Target | Architecture |
|---|---|
| Physical ESP32-C6 board | `esp32c6` |
| QEMU desktop build | `qemu` |

### List Games

```http
GET /api/games
```

Example:

```bash
python3 -m prg32 store-list \
  --store-url http://192.168.1.42:5080
```

Typical response shape:

```json
{
  "games": [
    {
      "id": "org.uniparthenope.tetris-c",
      "title": "tetris-c",
      "version": "1.0.0",
      "summary": "Tetris for PRG32",
      "tags": ["game", "c"],
      "architectures": ["esp32c6", "qemu"]
    }
  ]
}
```

Client note: PRG32 host tooling accepts a top-level array or an object with
`games`, `items`, or `cartridges`.

### Get Game Details

```http
GET /api/games/<id>
```

Returns one game detail record, including metadata, versions, assets, and
available architectures. Use this before showing a detailed setup-page preview.

Example:

```bash
curl http://192.168.1.42:5080/api/games/org.uniparthenope.tetris-c
```

### Download Assets

```http
GET /api/games/<id>/icon
GET /api/games/<id>/screenshot
GET /api/games/<id>/colophon
```

Expected behavior:

- `icon` returns compact image bytes when an icon was published;
- `screenshot` returns image bytes when a screenshot is available;
- `colophon` returns compact JSON using the `prg32-colophon-1.0` ABI.

These endpoints are optional for minimal classroom stores. Clients should handle
`404` by showing a simple text-only game record.

### Download A Cartridge

```http
GET /api/games/<id>/download?architecture=<architecture>&version=<version>
```

Parameters:

| Parameter | Required | Meaning |
|---|---:|---|
| `architecture` | yes | `esp32c6` or `qemu` |
| `version` | no | Requested semantic version; store default is usually latest |

Example:

```bash
python3 -m prg32 store-download org.uniparthenope.tetris-c \
  --store-url http://192.168.1.42:5080 \
  --architecture esp32c6 \
  --out build-esp32c6/tetris-c.prg32
```

Equivalent `curl`:

```bash
curl 'http://192.168.1.42:5080/api/games/org.uniparthenope.tetris-c/download?architecture=esp32c6&version=1.0.0' \
  --output tetris-c.prg32
```

Expected behavior:

- response body is the raw `.prg32` cartridge image;
- incompatible or missing architectures return `404` or another documented
  store-side error;
- downloaded physical cartridges should be uploaded to the board with
  `POST /api/games`.

## CartridgeStore Publishing API

Publishing endpoints are used by `python3 -m prg32`. Stores may require a
Bearer token.

Default host config:

```json
{
  "store_url": "http://192.168.1.42:5080",
  "store_token": "my-api-token"
}
```

Save it as:

```text
~/.prg32/config.json
```

Command-line `--store-url` and `--token` values take precedence.

### Publish A Bundle

```http
POST /api/publish/bundle
Authorization: Bearer <token>
Content-Type: multipart/form-data

bundle=<zip file>
```

The zip bundle contains:

```text
manifest.json
<architecture cartridge>.prg32
<optional icon/splash/colophon assets>
```

Manifest example:

```json
{
  "abi": "prg32-metadata-1.0",
  "id": "org.uniparthenope.tetris-c",
  "title": "tetris-c",
  "version": "1.0.0",
  "summary": "Tetris for PRG32",
  "tags": ["game", "c"],
  "assets": {
    "icon": "icon.png",
    "splash": "splash.png"
  },
  "architectures": [
    {"id": "esp32c6", "file": "tetris-c-esp32c6.prg32"}
  ]
}
```

Tool example:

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

Expected behavior:

- missing or invalid tokens commonly return `401`;
- invalid bundles return `400`;
- successful responses are JSON and normally create a pending submission;
- the game appears in the public catalog after an editor verifies it.

### Publish A Prebuilt Bundle

```http
POST /api/publish/bundle
Authorization: Bearer <token>
Content-Type: multipart/form-data

bundle=<zip file>
```

Tool example:

```bash
python3 -m prg32 pack-bundle \
  --manifest build-esp32c6/tetris-bundle/manifest.json \
  --out tetris.zip

python3 -m prg32 publish-bundle tetris.zip \
  --store-url http://192.168.1.42:5080
```

Use this endpoint when the build artifacts already exist or when publishing a
multi-architecture bundle.

`POST /api/publish` remains a compatibility alias for the same zip-bundle
upload shape. The Cartridge Store no longer accepts the old loose multipart
`.prg32` upload fields.

## MetricsServer API

Please refer to [Metrics API](/docs/measurement/metrics_api.md) for the full MetricsServer and performance API documentation.

## End-To-End Workflows

### Upload A Local Cartridge To A Board

```bash
python3 -m prg32 cartridge build examples/games/pong/c/game.c \
  --portable \
  --entry-prefix pong_c \
  --out build-esp32c6/pong.prg32

python3 -m prg32 upload build-esp32c6/pong.prg32 \
  --url http://192.168.4.1 \
  --slot cart0
```

### Publish Then Install From CartridgeStore

```bash
python3 -m prg32 publish \
  examples/games/tetris/c/game.c \
  --portable \
  --entry-prefix tetris_c \
  --name tetris-c \
  --id org.uniparthenope.tetris-c \
  --version 1.0.0 \
  --architecture esp32c6 \
  --store-url http://192.168.1.42:5080

python3 -m prg32 store-download org.uniparthenope.tetris-c \
  --store-url http://192.168.1.42:5080 \
  --architecture esp32c6 \
  --out build-esp32c6/tetris-c.prg32

python3 -m prg32 upload build-esp32c6/tetris-c.prg32 \
  --url http://192.168.4.1 \
  --slot cart0
```

## Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| `404` on a board endpoint | Wi-Fi API not enabled or wrong base URL | Check firmware config and board IP |
| `403` on `POST /api/games` | Upload support disabled | Enable `PRG32_GAME_UPLOAD_ENABLE` |
| `400` during upload | Invalid image, oversized image, or bad slot | Rebuild the cartridge and check `slot` |
| Empty board score list after reflashing with an erased score partition | Local score partition was erased | Re-submit scores or sync from the classroom service |
| Store discovery finds nothing | mDNS blocked or QEMU build | Enter the store URL manually |
| Store download missing architecture | Only another target was published | Publish `esp32c6` or `qemu` as needed |
| `401` on publish | Missing or invalid Bearer token | Add `--token` or `store_token` |
| No metrics appear on server | Metrics disabled or server unreachable | Check metrics Kconfig and server URL |


## Related Documentation

- `docs/cartridges.md`: cartridge upload workflow.
- `docs/cartridge_store.md`: CartridgeStore user workflow.
- `docs/setup_mode_cartridge_store.md`: firmware setup-mode integration notes.
- `/docs/cartridge_store/../cartridge_store/score_api.md`: focused score API guide.
- `//docs/measurement/../measurement/metrics_api.md`: performance and metrics field reference.
- `docs/cartridge_metadata.md`: metadata and colophon formats.
