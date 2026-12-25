# PRG32 Device Protocol

`prg32-io-1.0` is the binary development protocol shared by ESP32-C6 native
USB, QEMU UART-over-TCP, and the loopback-only PRG32-Qt development listener.
It lets the SDK, the PRG32-Construction-Kit and the CartridgeStore upload, run,
debug where supported, press controller keys, copy cartridge saves, run the
audio self-test and the audio stress test, and retrieve performance results
without Wi-Fi. The
running firmware recognizes the first valid frame; there is no upload mode and
no reset into the ROM bootloader.

Implementations:

| Side | File |
|---|---|
| Firmware receiver | [`components/prg32/prg32_usb_protocol.c`](../../components/prg32/prg32_usb_protocol.c) |
| Python SDK client | [`prg32/usb_protocol.py`](../../prg32/usb_protocol.py) |
| Browser client guide | [Web-to-USB cartridge deployment](web_usb_deployment.md) |

## Transport and framing

- ESP32-C6: USB Serial/JTAG CDC on the board's native USB connector. The baud
  rate is ignored by the hardware; hosts conventionally open it at 115200.
- ESP32-P4: UART 0 through the Waveshare DEV-KIT's USB-UART bridge (profiles
  `p4devkit1_ili9341` and `p4devkit1_lt8912b`), or the chip's own USB
  Serial/JTAG on the Olimex ESP32-P4-PC's USB-C connector (profile
  `p4pc_olimex_hdmi`). `CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG` chooses USB
  Serial/JTAG; it is on for every ESP32-C6 board build, off for QEMU, and set
  by the pin profile on the ESP32-P4
  ([ESP32-P4](../usage/esp32p4.md#find-the-port-and-flash)).
- QEMU: UART 0 TCP server, commonly `socket://127.0.0.1:5555`.
- PRG32-Qt: `socket://127.0.0.1:8081`; the listener is deliberately loopback
  only because the protocol has no authentication.

The firmware console shares the line with protocol frames on ESP32-C6 and
QEMU, so hosts must search for the frame magic and ignore text between frames.
The firmware never lets console text land inside a frame: it routes the
console through the same driver as the protocol
(`usb_serial_jtag_vfs_use_driver()` or `uart_vfs_dev_use_driver()`) and writes
each reply frame, header and payload, in one driver call. A reply frame is at
most 1,024 bytes, the size of the ESP32-C6 transmit ring, so RESULT_DATA
carries at most 768 bytes of performance JSON per frame; hosts request chunks
until the final flag, as before.

### Modem-control lines

The ESP32-C6 USB Serial/JTAG peripheral resets the chip when the host asserts
RTS while DTR is released. Operating systems and browsers assert **both** DTR
and RTS when a port opens, which is harmless, and release both together when it
closes, which is also harmless. Changing the two lines one after the other
passes through the reset state. A host must therefore:

- leave DTR and RTS exactly as the operating system set them at open;
- never request `dtr=False`/`rts=False` separately (pyserial clears DTR first,
  which restarted the firmware on every connection before October 2026);
- if a line state must be changed, change both in one call, for example Web
  Serial `port.setSignals({dataTerminalReady: false, requestToSend: false})`.

USB-UART development boards with the classic two-transistor auto-reset circuit
follow the same rule.

### Frame header

Each frame begins with this packed, little-endian 24-byte header:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 8 | `PRG32IO\0` magic |
| 8 | 1 | version (`1`) |
| 9 | 1 | message type |
| 10 | 2 | flags |
| 12 | 4 | request ID |
| 16 | 4 | payload size, at most 16384 |
| 20 | 4 | IEEE CRC-32 of the payload (the `zlib.crc32` polynomial) |

The magic makes decoding self-synchronizing when firmware logs share the
stream. Every request receives a response with the same request ID. Status
responses use compact UTF-8 JSON with `ok` and either `message` or `error`.
A frame whose payload CRC does not match is answered with
`{"ok":false,"error":"payload checksum mismatch"}` so the host fails
immediately instead of waiting for its timeout. A frame whose bytes stop
arriving for one second is abandoned and the receiver searches for the next
magic.

Flag bit 0 marks the final chunk of a response. On a `PERFORMANCE_GET`
request the same bit asks the firmware to restart the result document from the
beginning; hosts set it on their first request. Flag bit 1 on a `SAVE_IMPORT`
request marks a chunk sent again because its reply was lost
([save messages](#save-messages)).

On QEMU, bytes outside frames are the emulator keyboard and are forwarded to
the keyboard decoder, including a partial magic that turns out not to be a
frame.

## Messages

| Type | Name | Payload |
|---:|---|---|
| `0x01` | HELLO | empty/JSON; returns capabilities and runtime contract |
| `0x02` | UPLOAD_BEGIN | metadata JSON |
| `0x03` | UPLOAD_DATA | `uint32 offset` followed by 1 to 4096 bytes |
| `0x04` | UPLOAD_END | optional JSON; verifies size and CRC |
| `0x05` | RUN | JSON containing `slot` |
| `0x06` | DEBUG | JSON containing `slot`; PRG32-Qt only |
| `0x07` | PERFORMANCE_GET | empty; returns result data |
| `0x08` | WIFI_SCAN | empty; returns nearby and stored networks ([Wi-Fi](#wi-fi-messages)) |
| `0x09` | WIFI_SET | JSON with `ssid` and `password`; stores and joins a network |
| `0x0A` | WIFI_FORGET | JSON with `ssid`; erases a stored network |
| `0x0B` | KEY | JSON with `action`, `keys`, `hold_ms`; presses or releases controller keys ([Key messages](#key-messages)) |
| `0x0C` | SAVE_LIST | empty/JSON with `start`, `app`; one page of the stored saves ([Save messages](#save-messages)) |
| `0x0D` | SAVE_EXPORT | JSON with `app`, `slot`, `offset`, `sequence`; returns SAVE_DATA |
| `0x0E` | SAVE_IMPORT | `uint32 offset` followed by 1 to 4096 bytes of a `.prg32sav` container |
| `0x0F` | SAVE_DELETE | JSON with `app`, `slot` |
| `0x10` | AUDIO_SELFTEST | empty; runs the audio engine's self-test, returns each output's SHA-256 ([audio self-test](#audio-self-test)) |
| `0x11` | AUDIO_STRESS | `{"seconds":n}` starts the audio stress test, `{"stop":true}` stops it, empty reads it; returns the run's status ([audio stress test](#audio-stress-test)) |
| `0x12` | TYPE | JSON with `text`; queues up to 32 characters for `prg32_read_key()` ([Type messages](#type-messages)) |
| `0x80` | STATUS | response JSON |
| `0x81` | RESULT_DATA | performance JSON; flag bit 0 marks the final chunk |
| `0x82` | SAVE_DATA | 12-byte prefix and up to 960 bytes of a save container; flag bit 0 marks the last piece |

### HELLO response

```json
{"ok":true,"protocol":"prg32-io-1.0",
 "capabilities":["upload","run","performance","keys","saves"],
 "keys":["LEFT","RIGHT","UP","DOWN","A","B","START","C","D","L","R"],
 "debug_supported":false,
 "firmware":"5202077","target":"esp32c6",
 "profile":"prg32_breadboard1_esp32c6devkit_ili9341_max98357a","slots":8,
 "max_chunk":4096,"max_payload":16384,
 "runtime":{"cart_ram_size":131072,"cart_max_size":131072,
            "cart_abi_major":1,"cart_abi_minor":1,
            "heap_free":120220,"heap_largest":94208,
            "psram_size":0,"psram_free":0,
            "uptime_ms":12418,"reset_reason":"POWERON"}}
```

`firmware`, `target`, `slots`, `max_chunk`, `max_payload` and
`runtime.cart_abi_minor` were added in October 2026. `slots` is 8 on ESP32-C6
and QEMU and 32 on the ESP32-P4 since 2026-12-15
([cartridge slots](cartridges.md#cartridge-slots)). Hosts must treat missing
fields as unknown and fall back to 1024-byte chunks. `target` is the IDF target
(`esp32c3` for the QEMU build). `capabilities` contains `"wifi"` only when the
firmware was built with Wi-Fi (not on QEMU); hosts must check it before
sending a [Wi-Fi message](#wi-fi-messages). `capabilities` contains
`"keys"` when the firmware accepts the [KEY message](#key-messages), and the
`keys` field, added with it, lists the key names that firmware accepts.
`capabilities` contains `"saves"` when the firmware accepts the
[save messages](#save-messages) (2026-12-03), `"audio_selftest"` when it
accepts [AUDIO_SELFTEST](#audio-self-test) (2026-12-05), and `"audio_stress"`
when it accepts [AUDIO_STRESS](#audio-stress-test) (2026-12-05, Phase D
increment 17), and `"type"` when it accepts [TYPE](#type-messages)
(2026-12-06, Phase E increment 5). `runtime.heap_free` and
`runtime.heap_largest` (free 8-bit heap and its largest block, in bytes, at
the time of the reply) were added on 2026-10-29 for memory measurements; see
[Maximizing free heap](../hardware/memory.md#maximizing-free-heap).
`runtime.uptime_ms` (milliseconds since the firmware started) and
`runtime.reset_reason` (why the chip last started, the names of
[`GET /api/runtime`](api.md)) were added on 2026-12-07 (Phase F increment
14) so that a host can tell whether, and why, the board restarted.
`runtime.psram_size` and `runtime.psram_free` (bytes of PSRAM in the heap
and free; 0 and 0 without PSRAM) were added on 2026-12-13; with PSRAM,
`heap_free` and `heap_largest` still count internal SRAM only
([external RAM](platform_port.md#external-ram-psram)).
`profile` (2026-12-17) is the [profile ID](../usage/profiles.md#profile-ids)
the firmware was built for, such as
`waveshare_none_esp32p4devkit_ili9341_es8311`, and `qemu` for the QEMU
builds; a firmware built with a profile of the user's own reports its
`CONFIG_PRG32_DEFAULT_PIN_PROFILE`, and a menuconfig Custom profile `custom`.
A host can compare it with the profile it is about to flash, so that a
firmware goes to the board it was built for. Firmware built before
2026-12-17 does not send it.

### Upload sequence

UPLOAD_BEGIN metadata contains `name`, `slot` (`cart0` up to the last slot
HELLO's `slots` counts: `cart7` on ESP32-C6 and QEMU, `cart31` on the ESP32-P4;
no leading zero, so `cart08` is refused), `size`,
`crc32`, and `command`. The command is `store`, `run`, `debug`, or
`performance`; any other value is rejected. Firmware validates the metadata
**before** erasing anything, then:

1. pauses the main loop and setup menu, unloads the running cartridge, and
   shows the upload screen;
2. erases only the sectors the image needs plus one guard sector (a 24 KiB
   cartridge erases 28 KiB instead of the whole 128 KiB slot);
3. accepts ordered UPLOAD_DATA chunks, writing each to flash and updating the
   running CRC. A chunk that repeats the previous one exactly (a host resending
   after a lost reply) is acknowledged without being written twice; any other
   offset is rejected as out of order;
4. on UPLOAD_END checks length and CRC, validates the stored cartridge
   (header, sizes, ABI, and payload CRC, read through a flash mapping), and
   for `run`/`performance` selects it.

Every STATUS reply to UPLOAD_DATA reports `received` and `total` bytes.
UPLOAD_END returns `name`, `slot`, `size`, and `running`.

### Wi-Fi messages

Added on 2026-10-30. All three reply with STATUS JSON and are refused with
`upload in progress` during an upload, and with
`Wi-Fi is not available in this build` on firmware without Wi-Fi. The firmware
side is described in [stored networks](../usage/network.md#stored-networks).

**WIFI_SCAN** scans for about 3 to 5 seconds. A connected board scans without
dropping its connection; otherwise the radio restarts for the scan and the
saved mode comes back afterwards.

```json
{"ok":true,
 "networks":[{"ssid":"LabNet","rssi":-51,"channel":9,"auth":"WPA2","known":true}],
 "known":["LabNet"],"connected":"LabNet","ip":"192.168.1.20","truncated":false}
```

`networks` holds one entry per SSID (its strongest access point), strongest
first, hidden networks left out, at most 16. Weaker entries are removed until
the reply fits one 1,024-byte frame, and `truncated` is then `true`. `known`
lists the stored network names, newest first; passwords are never sent.

**WIFI_SET** `{"ssid":"LabNet","password":"..."}` stores the network and joins
it. The SSID is 1 to 31 characters; the password is empty (open network) or 8
to 63 characters. The firmware waits up to 20 s for an address. On success it
replies with `connected`, `ip`, and `known`, and the network becomes the first
stored one. On failure it restarts the previous Wi-Fi configuration and replies
`{"ok":false,"error":"<reason>"}`, for example `NO AP FOUND`, `AUTH FAILED`,
or `connect timeout`; nothing is stored. Hosts should allow 60 s for the reply.

**WIFI_FORGET** `{"ssid":"LabNet"}` erases the network and its password and
replies with `known`, `connected`, and `ip`; an SSID that is not stored is
answered with `network is not stored`. Forgetting the network in use switches
to the next stored network, or to access-point mode when none is left.

### Key messages

Added on 2026-10-30. **KEY** lets a developer or a test press the controller
buttons of a running device, with the same effect as the physical buttons on
ESP32-C6 and the keyboard on QEMU: cartridges and the setup menu read remote
keys through `prg32_controller_read()`, joined with the other inputs, and see
no difference.

```json
{"action":"press","keys":["UP","A"],"hold_ms":200}
```

| Field | Meaning |
|---|---|
| `action` | `press` (the default when missing) or `release` |
| `keys` | array of key names from HELLO `keys`. `SELECT` is accepted as a second name for `START`, which is one button ([input](framework_manual.md#input)). Several keys are pressed together |
| `hold_ms` | how long a press lasts, 1 to 60000; 200 when missing |

Every press is released by the firmware, so a host that disappears cannot leave
a key stuck for more than 60 s. `release` ends a press early; a `release` with
missing or empty `keys` releases all remote keys. To hold a key for an
unknown time, send `press` with a long `hold_ms`, then `release`.

The reply is STATUS JSON listing the remote keys still down, which for a press
includes the new keys: the reply does not wait for the release.

```json
{"ok":true,"active":["UP","A"]}
```

A game polls input once per frame and a frame can outlast a short press, so a
key stays down until `hold_ms` has passed **and** two controller reads have
returned it (the main loop reads once per frame, just before the cartridge's
update). A press is therefore never lost between two frames, and a press sent
while nothing reads input is delivered to the next reader. To send a sequence so that the game also sees
each release, wait at least one frame after `hold_ms` and at least two frames in
all before the next request; a press sent while the same key is still down
extends it and is not a new press. `prg32 esp32c6 key` waits `--hold-ms` plus
`--gap-ms`, which by default is 300 ms in all.

Errors, each with no key changed: `invalid key request`, `invalid key action`,
`keys must be an array`, `unknown key <name>` (one unknown name refuses the
whole request), `missing keys` (a press with none), `invalid hold_ms`, and
`upload in progress` (the main loop is paused, so nothing would read the key).

Since Phase D increment 18 the firmware parses KEY with the same code as
[`POST /api/key`](api.md#controller-keys) (`prg32_key_request.c`), so a host
on the board's network can press keys with the same JSON and get the same
errors; only `upload in progress` is the protocol's own.

Remote keys are released when an upload begins and on every `RUN`, so a key does
not reach the next cartridge. A+B+DOWN is the
[restart hotkey](framework_manual.md#system-hotkey) whatever the source of the
keys: a host that holds the three together for 2 seconds restarts the firmware.
Send them with a `hold_ms` of 2500 or more; the default 200 ms does not restart
(it did until 2026-12-25).

Hosts check for the `keys` capability first; firmware without it replies
`unsupported protocol message`. Adding a button is described in
[device protocol consistency](../agents/device_protocol_consistency.md#adding-a-controller-key).

### Type messages

Added on 2026-12-06 (Phase E increment 5). **TYPE** types text for
[`prg32_read_key()`](abi.md#typed-keys) on any target, as a keyboard would:
the characters join the same queue as the QEMU keyboard and the ESP32-P4's
USB keyboards. Unlike KEY it presses no button, so `prg32_input_read()` does
not see it; to move or select, use [KEY](#key-messages).

```json
{"text":"hello\n"}
```

| Field | Meaning |
|---|---|
| `text` | 1 to 32 characters: printable ASCII (32 to 126), and newline (Enter), tab, backspace (8), escape (27), and delete (127), written as JSON escapes (`\n`, `\t`, `\b`, `\u001b`, `\u007f`) |

A text is typed whole or refused, never cut: the firmware checks every
character first, and queues them only when the queue (32 keys, shared with
the keyboards) has room for all of them. The reply gives the characters typed
and the keys now waiting:

```json
{"ok":true,"typed":6,"pending":6}
```

Errors, each with no key typed: `invalid type request`, `missing text` (no
`text`, not a string, or empty), `text too long` (over 32 bytes), `cannot type
character 0xNN` (the first byte that cannot be typed: a carriage return, a
control character, or a byte of non-ASCII UTF-8), `typed keys not read yet`
(the queue has too little room), and `upload in progress`.

Keys wait until a cartridge reads them and are dropped when a cartridge loads,
as typed keys always are ([typed keys](abi.md#typed-keys)): a text typed in a
menu, or before `RUN`, does not reach the next cartridge. With the setup menu
or a cartridge that never calls `prg32_read_key()` in front, the queue fills
after 32 characters and later requests are refused with `typed keys not read
yet`. Hosts send longer texts in pieces of at most 32 characters and resend a
refused piece until the cartridge has read the queue. `type_text()` in
`prg32/usb_protocol.py` does this and gives up after 10 s without progress
(`type_text_with()` does the same over any transport, such as
[`POST /api/type`](api.md#typed-text), the same request over HTTP);
it also turns `\r\n` and `\r` into one newline. `prg32 {esp32c6,esp32p4,qemu}
type` uses it ([tooling](../usage/tooling.md)).

Hosts check for the `type` capability first; firmware without it replies
`unsupported protocol message`. The parser is in
`components/prg32/prg32_key_request.c`, next to KEY's.

### Save messages

Added on 2026-12-03 (save ABI 1.9, Phase F increment 2). They copy cartridge
saves between the console and a host as `.prg32sav` containers, the bytes the
console stores ([save ABI](save_abi.md#export-and-import)). They work with or
without a running cartridge, also during an upload, and name the application
explicitly: `app` is its identity (`org.example.game`, `name:Pong`), `slot` is
0 to 8. Hosts check for the `saves` capability first; firmware without it
replies `unsupported protocol message`. A save write can compact the save
region first, which erases a 256 KiB bank: hosts should allow 30 s for
SAVE_IMPORT and SAVE_DELETE replies.

**SAVE_LIST** `{"start":0,"app":"org.example.game"}`, both optional (an empty
payload lists everything):

```json
{"ok":true,"saves":[{"app":"name:SaveDataC","slot":0,"size":4,"schema":1,
 "sequence":1,"timestamp":0}],"count":3,"capacity":262112,"used":16728,
 "slots":9,"max_size":16384,"app_quota":65536,"next":1}
```

One reply holds as many saves as fit in a frame. `next`, present only when
more remain, is the `start` of the next request. Since Phase F increment 3
(2026-12-06) the first page (`start` 0) also has `store`: the
[store counters](save_abi.md#store-counters), an object of numbers and the
boolean `dirty`. Hosts that do not know it ignore it. `count` is the number of
saves of all applications; `capacity` and `used` are bytes, container headers
included. The list is not a snapshot: a save written between two pages can be
missed or listed twice.

**SAVE_EXPORT** `{"app":"name:SaveDataC","slot":1,"offset":0}` returns a
SAVE_DATA frame: little-endian `uint32` offset, total container size, and the
save's sequence, then up to 960 container bytes from `offset`. Flag bit 0
marks the last piece. Hosts request the next offset until then, adding
`"sequence"` from the first piece to every later request; the firmware answers
`save changed during export` when the save was rewritten meanwhile, so the
host never joins pieces of two versions (the SDK then starts over once).

**SAVE_IMPORT** sends a container in chunks: `uint32 offset`, then 1 to 4096
bytes. Offset 0 starts a new import (discarding an unfinished one) and must
hold the whole 112-byte header, which is checked at once. Chunks follow in
order; each is answered with `{"ok":true,"received":n,"total":t}`. The
firmware keeps the container in RAM and writes nothing before the last chunk;
then it validates the whole container and stores it, and the last reply adds
the stored save:

```json
{"ok":true,"received":116,"total":116,"stored":{"app":"name:SaveDataC",
 "slot":1,"size":4,"schema":1,"sequence":5,"timestamp":0}}
```

A host whose reply was lost sends the same chunk again with flag bit 1: the
firmware answers it again, after the last chunk too, without storing the save
a second time. Without that flag, offset 0 always starts a new import. An
import whose chunks stop for 10 s is abandoned. Errors end the import: `first
save chunk must hold the 112-byte header`, `out-of-order save chunk`, `no save
import in progress`, `invalid save chunk`, the container checks (`not a
.prg32sav container`, `unsupported save container version`, `save is larger
than 16 KiB`, `save slot out of range`, `save flags are not zero`, `reserved
bytes are not zero`, `invalid application identity`, `save length does not
match the container`, `save CRC mismatch`), and the store's `save quota
exceeded`, `save storage full`, `save storage error`, `save storage
unavailable`. After any of them the previous save of the slot is unchanged.

**SAVE_DELETE** `{"app":"name:SaveDataC","slot":1}` replies
`{"ok":true,"deleted":true}`, or `"deleted":false` when there was no save.

Errors shared by these messages: `invalid save request` (missing or invalid
`app`, `slot`, `offset`, or `start`), `save not found`, and `save storage
unavailable` (no `saves` partition).

### Audio self-test

Added on 2026-12-05 (Phase D increment 15). AUDIO_SELFTEST makes the
firmware render the audio engine's self-test scenarios and reply with each
output's SHA-256; the host compares them with the golden vectors
([board PCM self-test](audio_engine.md#board-pcm-self-test)). Hosts check for
the `audio_selftest` capability first; firmware without it replies
`unsupported protocol message`.

An empty payload, or `{"start":0}`, runs the test. The receiver answers only
when the run ends, which takes seconds on a board (the console plays silence
meanwhile): hosts allow 120 s. The outputs (37 since Phase D increment 19, 39
on the 32-voice ESP32-P4 build; 35 and 37 since increment 16, 12 in increment
15) do not fit in one
1,024-byte frame, so the reply lists the first outputs that fit and `next`:

```json
{"outputs":[{"file":"audio_default_notes_mono.pcm","bytes":35280,
 "sha256":"<64 hex digits>","render_us":55117}],"ok":true,"run":1,
 "target":"esp32c6","engine_rate":22050,"voices":8,"master_volume":96,
 "buffer_frames":441,"count":35,"render_us":1938008,"stack_free":4528,
 "next":5}
```

`{"start":5}` then reads the kept result from output 5 on, without running
again, until a reply has no `next`. Every page names the same `run`; a host
that finds another `run` (another host ran the test meanwhile) starts over.
`file` is the name of the golden file in `tests/golden/vectors.json`, `bytes`
its size, `render_us` the time of that output; the top-level `render_us` is
the whole run, and `stack_free` the least stack, in bytes, the receiving task
had left. Errors: `upload in progress`, `a cartridge is running: stop it
before the audio self-test`, `audio is not initialized`, `out of memory`,
`the audio task did not pause`, `the self-test data is missing`, `an engine
call in the self-test returned an unexpected result` (since increment 16),
`no audio self-test result` (a `start`
before any run), `invalid audio self-test request` (a `start` past the
outputs, or a payload that is not that JSON). The same run is served over
HTTP, the whole result in one reply, as
[`POST /api/audio/selftest`](api.md#audio-self-test). Since increment 17 a
run is also refused with `an audio stress run is active: stop it before the
audio self-test`.

### Audio stress test

Added on 2026-12-05 (Phase D increment 17). AUDIO_STRESS starts, stops or
reads the firmware's audio stress test: a task that drives the engine as
hard as a cartridge could while the audio task plays
([board stress test](audio_engine.md#board-stress-test)). The firmware
reports numbers; the host checks the limits. Hosts check for the
`audio_stress` capability first; firmware without it replies `unsupported
protocol message`.

| Payload | Effect |
|---|---|
| `{"seconds":n}` | starts a run of n seconds, 1 to 600, and answers at once |
| `{"stop":true}` | asks the running test to stop early; it restores the engine state within one 20 ms tick and ends as `stopped` |
| empty or `{}` | only reads |

Every reply is the status of the current or last run, at most about 600
bytes, in one frame:

```json
{"ok":true,"state":"done","run":1,"seconds":60,"elapsed_us":60011374,
 "target":"esp32p4","qemu":false,"voices":32,"engine_rate":22050,
 "output_rate":48000,"buffer_us":2666,"queue_us":24000,"tick_ms":20,
 "ticks":3001,"calls":111963,"frames":1323169,"underruns":0,
 "render_us":34312648,"render_max_us":7747,"stack_free":3000,
 "driver_stack_free":3388,"heap_before":138732,"heap_after":143136,
 "heap_min":133976,"heap_now":155916,"mod_restarts":0,"stolen":11391,
 "overridden":425,"dropped":0,"sched_late":1,"sched_refused":3001,
 "reserve_refused":4,"stale":12127}
```

`state` is `idle` (no run since boot), `running`, `done`, `stopped`,
`aborted` (a cartridge was loaded, or a slot erased, meanwhile: the state is
not restored) or `failed`. A host polls with an empty payload until it is no
longer `running`. `frames`, `underruns`, `render_us` and the loss counters
(`stolen` to `stale`) are differences over the run; `render_max_us` is the
longest buffer of the run; `stack_free` and `driver_stack_free` the least
stack, in bytes, the audio task and the driver have had left; `heap_before`,
`heap_after`, `heap_min` the free heap with the run's own memory taken, after
the restore, and at its lowest; `heap_now` the free heap as the reply is
made. `buffer_us` and `queue_us` are one output buffer and the I2S DMA queue;
`qemu` is true on QEMU, where the underrun counter and the timing are 0.
Errors: `upload in progress`, `a cartridge is running: stop it before the
audio stress test`, `an audio stress run or the audio self-test is active`,
`seconds must be 1 to 600`, `audio is not initialized`, `out of memory`,
`invalid audio stress request` (`seconds` 0 or not a number, both `seconds`
and `stop`, or a payload that is not JSON). The same test is served over
HTTP as [`POST` and `GET /api/audio/stress`](api.md#audio-stress-test).

## Device behavior

The upload screen shows the cartridge name, target slot, byte percentage, and
progress bar; it is redrawn at most every 200 ms because a full ILI9341 frame
costs about 150 ms. Completion is held for 1.2 s so the result is readable.

| Outcome | Screen | Slot afterwards | Next screen |
|---|---|---|---|
| `store` succeeded | UPLOAD SUCCESSFUL | new cartridge | setup (menu rebuilt) |
| `run`/`performance` succeeded | UPLOAD SUCCESSFUL | new cartridge | the cartridge |
| `debug` requested on hardware | none; refused before erase | unchanged | unchanged |
| CRC/length mismatch, invalid image, flash write error | red failure text | erased | setup |
| no frame for 10 s during an upload | UPLOAD TIMED OUT | erased | setup |
| verified but `run` could not start it | RUN FAILED | kept | setup |
| `RUN` succeeded | unchanged | unchanged | the cartridge |

Erasing a failed slot guarantees that setup never lists a partial image. A
`RUN` request is refused while an upload is in progress.

The table holds whichever setup screen is open. When an upload starts or a
cartridge is loaded, each setup screen that waits for input leaves
(`prg32_setup_interrupted()`) and control returns to the top-level menu, which
waits for the upload and then either hands over to the cartridge or rebuilds
its list of slots. "Setup" in the table is therefore always that top-level menu,
with its cursor kept. The same applies to
[`/api/games/select`](api.md). Settings already took effect when they were
changed, but text being typed and a network not yet confirmed are discarded.

A cartridge can open some of these screens itself from its `update` call: the
keyboard (`prg32_text_input`, `prg32_score_player_prompt`), Wi-Fi setup, and
`prg32_scoreboard_show`. The upload and `RUN` wait for that call to return,
and while they wait the receiver answers nothing, not even HELLO. So these
screens also leave, returning as if cancelled, whenever another task waits to
unload or replace the running cartridge (`prg32_cart_takeover_pending()`).
They ignore the loaded cartridge itself, which is their caller.

Setup does not leave until the step in progress has finished: a physical button
still held, a Wi-Fi scan, a Cartridge Store request or download, the audio test
tune, or a timed message. Those steps can draw over the upload screen until
then. Two transfers are not coordinated, so do not start a USB upload during a
Store download.

Physical firmware rejects the protocol `debug` command because its
instruction-interpreter semantics are implemented by PRG32-Qt. Native
ESP32-C6 cartridges are debugged through the same connector's USB Serial/JTAG
hardware interface with OpenOCD, GDB, and the symbol ELF produced by
`cartridge build --debug-elf`; see the
[cartridge guide](cartridges.md#debug-a-cartridge-on-esp32-c6-over-usb).

## SDK examples

On ESP32-C6, `--port` can be left out when one board is connected: the SDK
selects the only serial port with the Espressif USB Serial/JTAG ID
`303A:1001`, the same ID the browser clients filter on. Listing ports does not
open them, so detection cannot reset the board. See
[tooling](../usage/tooling.md#upload--run-cartridges).

```bash
python3 -m prg32 esp32c6 upload game.prg32 --slot cart0 --command run
python3 -m prg32 esp32c6 upload game.prg32 \
  --port /dev/cu.usbmodem101 --slot cart0 --command run
python3 -m prg32 esp32c6 upload game.prg32 \
  --port socket://127.0.0.1:5555 --command performance
python3 -m prg32 esp32c6 upload game.prg32 \
  --port socket://127.0.0.1:8081 --command debug
python3 -m prg32 esp32c6 performance \
  --port socket://127.0.0.1:8081 --out performance.json
```

Key commands use `key` on either target (`qemu key` defaults to
`socket://127.0.0.1:5555`). Each argument is one step, pressed after the
previous one is released, and `+` presses keys together:

Save commands use `save-list`, `save-export`, `save-import`, and `save-delete`
on either target ([tooling](../usage/tooling.md)):

```bash
python3 -m prg32 esp32c6 save-list
python3 -m prg32 esp32c6 save-export --all --out-dir saves/
python3 -m prg32 qemu save-import saves/name_Pong.slot0.prg32sav
```

```bash
python3 -m prg32 esp32c6 key UP UP A --port /dev/cu.usbmodem101
python3 -m prg32 esp32c6 key A+B --hold-ms 500 --port /dev/cu.usbmodem101
python3 -m prg32 esp32c6 key RIGHT --hold-ms 5000 --port /dev/cu.usbmodem101
python3 -m prg32 esp32c6 key --release --port /dev/cu.usbmodem101
python3 -m prg32 qemu key START
```

The SDK prints the device's firmware and target, refuses `debug` before
contacting the slot when `debug_supported` is false, limits `--chunk-size` to
the device's `max_chunk`, prints progress every 10%, and resends a chunk once
if its reply is lost.

Only initial firmware installation uses the ROM flasher. Subsequent cartridge
development uses the running-device protocol and does not require network
connectivity.

## Validation record

### 2026-12-15: 32 slots on the ESP32-P4

UPLOAD_BEGIN and RUN accept `cart0` to `cart31` on the ESP32-P4 (two digits,
no leading zero) and HELLO reports `"slots":32`; ESP32-C6 and QEMU keep eight.
On the Olimex ESP32-P4-PC over USB Serial/JTAG: HELLO gave 32, a 58,430-byte
upload to `cart31` with `run` started the game, RUN `cart31` started it again
after a reset, and RUN `cart08` was refused. QEMU passed `python3 -m prg32 test`
(HELLO, upload and run in `cart0`). Only `cart31` was written
([record](../../evidence/p4-32-slots-2026-12-15/checks.txt)).

### 2026-12-07: audio self-test with the EFx song

Phase D increment 19 adds the `modfunk` scenario: 37 outputs (39 on the
ESP32-P4), with no change to the message. On Espressif QEMU (ESP32-C3
machine, device protocol over the socket) 37 of 37 equal in 9.1 s, the
protocol task keeping 2,224 bytes of stack. The ESP32-C6 `pcb1` (37 of 37 in
44.1 s) and the ESP32-P4 (39 of 39 in 20.3 s) were run over HTTP.
Evidence:
[`evidence/phase-d-inc19-2026-12-07/`](../../evidence/phase-d-inc19-2026-12-07/checks.txt).
No cartridge slot was written.

### 2026-12-07: `full_deletes` in SAVE_LIST, unchecked imports

SAVE_LIST's `store` gained `full_deletes` (additive; `prg32-io-1.0`
unchanged), the deletes from a store with no room for a deletion record
([a full store](save_abi.md#a-full-store)). The SAVE_IMPORT and SAVE_DELETE
messages are unchanged; a delete from a full store now succeeds where it
returned `save storage full`. The host's `save_import(..., check=False)`
sends a container without its own check, so that `save-limits` can see the
device refuse 13 malformed ones, each with its reason (the 112-byte first
chunk, magic, version, header size, length, slot, flags, reserved bytes,
identity, a chunk past the length, CRC). Checked on Espressif QEMU (ESP32-C3
machine, QEMU 9.2.2 built from source, `PRG32_QEMU`) and on the ESP32-P4 over its
UART port; the ESP32-C6 `pcb1` over HTTP. Evidence:
[`evidence/phase-f-inc15-2026-12-07/`](../../evidence/phase-f-inc15-2026-12-07/checks.txt).

### 2026-12-17: profile in HELLO

`profile` was added to HELLO with the
[profile IDs](../usage/profiles.md#profile-ids); the change is additive and
keeps `prg32-io-1.0`. The reply buffer grew from 768 to 832 bytes for the
63-character field, and `tests/test_reset_reason.py` checks that the widest
reply fits it. The QEMU smoke test's HELLO answered `"profile":"qemu"`, and
every one of the 14 board IDs built with its ID in the firmware image; no
board was flashed, so no board's HELLO was read. Evidence:
[`evidence/profile-ids-2026-12-17/`](../../evidence/profile-ids-2026-12-17/checks.txt).

### 2026-12-13: PSRAM in HELLO

`runtime.psram_size` and `runtime.psram_free` were added to HELLO with
[PSRAM on the ESP32-P4](../hardware/memory.md#psram-on-the-esp32-p4); the
change is additive and keeps `prg32-io-1.0`. The reply buffer grew from 704
to 768 bytes, and `tests/test_reset_reason.py` checks that the widest reply
fits it. The ESP32-P4 answered over its UART port with `"psram_size":33554432`
and `heap_free` counting internal SRAM only; the QEMU smoke test's HELLO,
upload and `run` passed; the ESP32-C6 `pcb1` board reported `psram_size` 0
over HTTP. Evidence:
[`evidence/psram-c6-p4-test-2026-12-13/`](../../evidence/psram-c6-p4-test-2026-12-13/checks.txt).

### 2026-12-07: uptime and reset reason in HELLO

`runtime.uptime_ms` and `runtime.reset_reason` were added to HELLO (Phase F
increment 14); the change is additive and keeps `prg32-io-1.0`, and hosts
that do not know the fields ignore them. `tests/test_reset_reason.py` checks
the fields and that the widest reply fits the 704-byte buffer. On Espressif
QEMU (ESP32-C3 machine) the smoke test's HELLO, upload and `run` passed. On
the ESP32-P4 over its UART port HELLO answered
`"uptime_ms":12418,"reset_reason":"POWERON"` after a flash. The ESP32-C6
`pcb1` board, whose native USB port does not work, was read over HTTP only
(`GET /api/runtime`: `POWERON` after each of three flashes). Evidence:
[`evidence/phase-f-inc14-2026-12-07/`](../../evidence/phase-f-inc14-2026-12-07/checks.txt).

### 2026-12-06: store counters in SAVE_LIST

SAVE_LIST's first page gained the `store` object (additive; `prg32-io-1.0`
unchanged; hosts without it are unaffected, and `save-list` prints it when
present). `tests/test_save_faults.py` checks that the reply and
`GET /api/saves` name the same 18 counters as `prg32_save_stats_t`. Checked
on Espressif QEMU (ESP32-C3 machine, 9.2.2) and on the ESP32-P4
over its UART port: `save-list` showed the counters, a save went from the P4
to an ESP32-C6 `pcb1` board (over its HTTP API) and one from that board to
the P4, each identical except its sequence, and `save-faults` ran on the P4
over the protocol ([save ABI](save_abi.md#on-real-flash)). No cartridge slot
was written.

### 2026-12-06: TYPE message

TYPE and the `type` capability were added, with `prg32
{esp32c6,esp32p4,qemu} type`; the change is additive and keeps `prg32-io-1.0`.
`tests/test_type_protocol.py` runs the SDK client against a model of the
firmware queue (pieces of 32, the retry while the queue is full, giving up)
and checks the message number, capability, limit, and refusal text against
the firmware source; `tests/hid_keyboard_mouse_test.c` checks the firmware's
whole-or-nothing queueing and the characters it types. The
`evidence/type-text-2026-12-06/type_probe.py` script ran the same steps on
Espressif QEMU (ESP32-C3 machine) over the socket and on the ESP32-P4
over its UART port: 32 characters filled the queue with no reader
and the 33rd was refused; the read-key probe cartridge then read 62
characters typed in three requests, control keys included, in order; seven
malformed requests were refused with the errors above and typed nothing.
HELLO, uploads, `RUN`, and save export and delete behaved as before. The
ESP32-C6 `pcb1` firmware built; the attached C6 board's native USB port does
not answer, so it was not tested on hardware. Evidence:
[`evidence/type-text-2026-12-06/`](../../evidence/type-text-2026-12-06/checks.txt).

### 2026-12-05: audio self-test

AUDIO_SELFTEST and the `audio_selftest` capability were added, with
`prg32 {qemu,esp32c6,esp32p4} audio-selftest`; the change is additive and keeps
`prg32-io-1.0`. `tests/test_prg32_audio_selftest.py` checks the message number
against the firmware, the capability, and the SDK's paging (one run, every
page, a changed `run` refused).

The first build answered with a single 1,908-byte frame, which the receiver
refuses to send (frames are at most 1,024 bytes): QEMU logged `reply frame of
1908 bytes exceeds 1024` and the host timed out. The reply is now paged as
described above. On Espressif QEMU (ESP32-C3 machine) the test ran over the
socket with all twelve outputs equal to the golden vectors, the protocol task
keeping 2,252 bytes of stack; with a cartridge running it was refused with
the error above. On the ESP32-P4 over its UART port: twelve equal,
2,216 bytes of stack left. HELLO, uploads and `RUN` behaved as before (the
QEMU smoke test). The ESP32-C6 `pcb1` board, whose native USB port does not
work, was tested over HTTP only. Evidence:
[`evidence/phase-d-inc15-2026-12-05/`](../../evidence/phase-d-inc15-2026-12-05/checks.txt).
No cartridge slot was written on a board; in QEMU's flash `cart0` held the
increment 14 probe for the refusal check.

### 2026-12-05: KEY parser shared with HTTP

Phase D increment 18 moved the KEY request parser to
`components/prg32/prg32_key_request.c`, shared with
[`POST /api/key`](api.md#controller-keys); the message, its fields and its
errors did not change, and `prg32-io-1.0` is kept. On Espressif QEMU
(ESP32-C3 machine) over the socket: HELLO listed the eleven keys; a press, a
release of all keys, `unknown key X`, `invalid hold_ms` for 0 and 60001,
`keys must be an array`, `invalid key action`, `missing keys`, and a
fractional `hold_ms` (200.7, accepted) answered as before. The same requests
over HTTP on the ESP32-C6 `pcb1` and the ESP32-P4 gave the same
answers, refusals as status 400. `tests/test_key_protocol.py` and
`tests/test_prg32_soak.py` check the shared parser. Evidence:
[`evidence/phase-d-inc18-2026-12-05/`](../../evidence/phase-d-inc18-2026-12-05/checks.txt).
No cartridge slot was written.

### 2026-12-05: audio stress test

AUDIO_STRESS and the `audio_stress` capability were added, with
`prg32 {qemu,esp32c6,esp32p4} audio-stress`; the change is additive and keeps
`prg32-io-1.0`. `tests/test_prg32_audio_stress.py` checks the message number
against the firmware, the capability, the SDK's three requests, and the
host's limits. HELLO grew by 15 bytes, within its 704-byte buffer (about 553
bytes at most with every key name). On Espressif QEMU (ESP32-C3 machine)
over the socket: a 20 s run met every limit that applies, a self-test sent
during a run was refused with the error above, a stop ended a run as
`stopped` after 3.0 s, `{"seconds":0}` was refused by the SDK and
`{"seconds":601}` by the firmware, a cartridge uploaded with `RUN` during a
run ended it as `aborted`, a start was then refused with the cartridge
running, and the self-test afterwards matched all 35 golden vectors. QEMU's
flash image `cart1` holds that cartridge. On the ESP32-P4
over its UART port: a 60 s run met every limit, the reply 552
bytes. The ESP32-C6 `pcb1` was tested over HTTP only. Evidence:
[`evidence/phase-d-inc17-2026-12-05/`](../../evidence/phase-d-inc17-2026-12-05/checks.txt).
No cartridge slot was written on a board.

### 2026-12-05: audio self-test of every audio vector

Phase D increment 16 raised the self-test to 35 outputs (37 on the ESP32-P4)
with no change to the message: the host read the longer result page by page,
each page within the 1,024-byte frame. On QEMU (socket) 35 of 35 equal in 8.3 s,
the protocol task keeping 2,240 bytes of stack; on the ESP32-P4 (UART
port) 37 of 37 in 18.7 s, 2,216 bytes left. Evidence:
[`evidence/phase-d-inc16-2026-12-05/`](../../evidence/phase-d-inc16-2026-12-05/checks.txt).
No cartridge slot was written.

### 2026-12-03: save messages

SAVE_LIST, SAVE_EXPORT, SAVE_IMPORT, SAVE_DELETE, SAVE_DATA, the `saves`
capability, and the `save-*` commands were added; the change is additive and
keeps `prg32-io-1.0`. The store calls behind them run on the host in the
[golden transfer trace](golden_vectors.md), and `tests/test_save_protocol.py`
runs the SDK client against a model of the handlers and checks the message
numbers against the firmware source.

On Espressif QEMU, on the ESP32-C3 machine and on the patched ESP32-C6 machine,
`evidence/phase-f-inc2-2026-12-03/save_transfer_e2e.py` passed 22/22 on each:
HELLO lists `saves`; the save_data demo's saves listed and exported while it
ran; delete, and delete of a missing save; an import into the running demo's
slot; a 16 KiB save of another application in five chunks, exported back
identical; a resent last chunk answered without a second store; a damaged
container, a short first chunk, slot 9, a chunk with no import, a stale
export sequence, and a missing save refused; the 64 KiB quota; and after a
QEMU restart the saves listed again and the demo showing the imported coin
count. A save exported from the ESP32-C3 machine was imported on the ESP32-C6
machine with `qemu save-import`, and read back identical except for its
sequence. HELLO, uploads, and `RUN` behaved as before (both QEMU smoke tests).

Not exercised: an ESP32-C6 board (the `pcb1` firmware was built, not flashed),
a lost reply on a real link, and the timing of an import that compacts.
No board cartridge slot was written. In QEMU flash copies, `cart1` held the
save_data demo and the `saves` partition was erased first.

### 2026-11-04: a cartridge's scoreboard no longer stops the receiver

In the [whole-Store check](../cartridge_store/cartridge_store.md#whole-store-check-2026-11-04)
on firmware `c53c491`, START on the title of `org.riscv-prg32.spiriti-napoli97`
opened `prg32_scoreboard_show()`, which waits for A, B, or SELECT. The next
UPLOAD_BEGIN called `prg32_cart_unload()`, which waited for the cartridge lock
held by that `update` call: no reply, then no reply to anything, until a
physical button or a reset. The console kept printing, so the firmware had not
crashed. Earlier records passed only because their keys happened to close the
scoreboard first. `RUN` waited the same way in `prg32_cart_load_stored()`.

The fix counts the tasks waiting for the lock to unload or replace a cartridge
(`lock_cart_for_takeover()` in `prg32_cart.c`), `prg32_setup_interrupted()`
reports them even when setup is not open, and the scoreboard checks it. The
wire format did not change. On ESP32-C6 `breadboard1`, with the scoreboard
open each time: a `run` upload was answered in 1.8 s and `RUN` in 0.2 s, and
HELLO answered afterwards. `tests/test_setup_takeover.py` fails if a takeover
path or the scoreboard loses its check. The test wrote `cart7`, later restored.

Still open: while a cartridge sits in such a screen, HTTP requests that take
the graphics or cartridge lock (`/api/screenshot.bmp`, `/api/runtime`) wait for
it to leave; they are not answered until a button closes the screen.

### 2026-10-30: a connected console lists networks

Opening INFRASTRUCTURE while connected used to scan for about 600 ms and show NO
NETWORKS FOUND, every time. Stopping the radio raised a disconnect event whose
handler waited 1 s and then called `esp_wifi_connect()`, which ended the scan.
`scan_networks_locked()` now clears `sta_autoconnect` before the stop, and the
handler checks it again after the wait. While the radio is stopped the status is
OFF and the IP is `-`, because that event no longer changes them. `WIFI_SCAN` from a
connected station did not stop the radio and is unchanged. The wire format did not
change.

On ESP32-C6 (`prototype1`), with the serial log counting what each scan found:

- Before: 0 networks from a connected console in each of three scans, 24 when
  already disconnected. After: 22 to 25 in all four scans.
- With the fix, these rows of the
  [table below](#2026-10-30-paths-the-earlier-records-left-out) passed again: the
  list, keyboard, and confirmation exits (7 of the 8, without a `run` upload from the
  keyboard), saved access-point mode, `WIFI_SET` of an absent and a stored network,
  B from the no-networks and enterprise screens, and the connection wait. The rows
  that used the test build used it again, with the fix applied. `RUN` from the
  no-networks and enterprise screens was not repeated.
- Time from B on the network list until the HTTP API answered, six runs each:
  5.0 to 29.0 s before (median 7), 6.4 to 35.1 s after (median 13). The poll can
  take up to 11 s, so these are coarse; the runs do not show whether the fix
  changes this time.

`tests/test_wifi_protocol.py` fails if either check is removed. QEMU has no Wi-Fi;
its firmware was only built. No physical button was pressed.

The tests wrote `cart7` and NVS, both restored from `esptool read_flash`, and compared
with the backup.

### 2026-10-30: paths the earlier records left out

Firmware `c14d1dd` on ESP32-C6 (`prototype1`) and, built from the same source,
on Espressif QEMU. Key commands drove the screens; no physical button was pressed
and the panel was not looked at, so the screen evidence is `/api/screenshot.bmp`.
The wire format did not change.

| Check | Result |
|---|---|
| HELLO, `store`, `run`, bad slot, corrupt frame, wrong image CRC, `RUN` during an upload, abandoned upload, reconnection, unknown key | 11/11 on both targets |
| [Key gameplay check](../../tests/key_gameplay/README.md) | 29/29 on both targets |
| Setup takeover: every screen, by `run` upload and by `RUN` | 21/21 on QEMU; on the ESP32-C6 all passed once the check allowed for a screenshot caught mid-draw |
| `/api/games/select` from the top menu, ABOUT, RUN CARTRIDGE, SETUP, and the Store keyboard | 5/5, ESP32-C6 |
| Network list, keyboard, and confirmation with networks really listed: B and `RUN` from each, `run` upload from the first two | 8/8, ESP32-C6 |
| Saved access-point mode: set up with keys, B and `RUN` from the list | radio back in softAP, seen in the serial log |
| `WIFI_SET` during the list: absent network | refused with `NO AP FOUND`; B restored the saved network |
| `WIFI_SET` during the list: stored network | joined; leaving did not restart the radio |
| No-networks screen: B and `RUN` | passed |
| Enterprise-network screen: B and `RUN` | passed |
| Connection wait: connected, left by `RUN` after 329 ms, left by B after 586 ms, wrong password | passed; the wrong password ended at 30 s |
| Store found-URL screen: B, SELECT saves, `run` upload | passed |
| Store installed screen: B, SELECT runs it, `RUN`, `run` upload | passed |

The no-networks, enterprise, and connection-wait rows, and the `WIFI_SET` of a stored
network, ran on a scratch test build of the same source. It logs screen titles to the serial port, forces
the no-networks and enterprise cases, lists only stored networks, and reuses the
stored password on request. The Store rows used a local CartridgeStore and a small
mDNS responder sending PTR, SRV, TXT, and A records, as zeroconf does; the Store's own
zeroconf advertisement was not run.

Problems found, none caused by this revision's changes. The first is
[fixed](#2026-10-30-a-connected-console-lists-networks); the others are still open:

- **A connected console listed no networks.**
- **SELECT on Store details also presses RUN NOW over key commands.** `run_detail()`
  starts the download without waiting for the release, so the key command is
  still down afterwards and the installed screen is skipped. A works. A button held
  until the download ends should do the same; this was not tried.
- **Discovery silently misses an advertisement without its address.** A service
  registered with macOS `dns-sd`, seen by other computers, gave NOT FOUND in under
  2 s with no log line.
- **Setup screens can keep a cartridge's chrome.** After DeviceDemo+ ran, the Store
  screens still showed its title and FPS text.

The two records below say the network list, keyboard, and confirmation were
exercised. Those runs opened them from a connected console, so what they exercised
was the no-networks screen; this record replaces them for those screens.

Still not exercised: physical buttons and the panel, the real Store's mDNS
advertisement, and a real enterprise network.

The tests wrote `cart7` and NVS, both restored from `esptool read_flash`. All eight
slots, NVS, and `scores` were compared with the backup and are identical.

### 2026-10-30: saved Wi-Fi mode returns after a setup scan

Leaving the setup network screens without connecting now
[starts the saved Wi-Fi mode again](../usage/network.md#setup-menu-configuration).
Before, the scan left the radio stopped until reboot, so the HTTP API stopped
answering. The wire format did not change.

Each case ran on firmware for ESP32-C6 (`prototype1`) on `/dev/cu.usbmodem1101`,
in infrastructure mode and connected, after a restart. Key commands opened the
network list, and `/api/runtime` and `/api/screenshot.bmp` were polled while it
was open and after leaving.

- Control, on firmware built before this change: B from the list and `RUN` from
  the list both left HTTP down for the full 30 s observed.
- B from the network list, keyboard, and confirmation screen: both endpoints
  answered 4.9 to 6.0 s later, and the screenshot showed the Wi-Fi menu with
  status CONNECTED.
- `RUN` from the same three screens: the cartridge started, and both endpoints
  answered 7.4 to 8.0 s later with the cartridge on screen.
- HTTP was down on every case while the list was open, so each one left a
  stopped radio. The confirmation screen cannot be seen with the radio off; the
  key sequence that reaches it was checked by screenshot on the AP keyboard, where
  it moved on to the next field.

Not exercised: a saved access-point mode, the no-networks screen, a `run` upload,
and a `WIFI_SET` arriving while the list is open. The board's saved mode is
station. No network was confirmed, so these screens saved no setting.

No cartridge slot was written; all eight were read with `esptool read_flash`
before and after the tests and are identical.

### 2026-10-30: setup screens give way to a cartridge

Every setup screen that waits for input now leaves when an upload starts or a
cartridge is loaded ([device behavior](#device-behavior)). Each screen was opened
with key commands on firmware for ESP32-C6 (`prototype1`) on
`/dev/cu.usbmodem1101` and for Espressif QEMU, then a cartridge was started with
a `run` upload and, separately, with `RUN`. The check read the state the
cartridge drew and pressed START and RIGHT to prove it received the keys:
`/api/screenshot.bmp` on the ESP32-C6, the panel framebuffer on QEMU.

- Both targets: `cartridge_picker`, `cartridge_context_menu`,
  `default_cartridge_picker`, `settings_menu`, `audio_menu`, `developer_menu`,
  `about_menu`, the Store setup menu, and the keyboard opened from it. QEMU passed
  21/21.
- ESP32-C6 only, because QEMU has no Wi-Fi or Store connection: the Wi-Fi mode
  menu, forget list and confirmation, AP keyboard, Store list, and Store details.
  With the screens above, the board passed 33/33.
- A `store` upload over two submenus and a corrupt image over a third ended on the
  top-level menu with keys working, on both targets.
- The Wi-Fi network list, password keyboard, and confirmation, on the ESP32-C6: a
  setup scan leaves the radio stopped, so the screenshot is unavailable. All six
  cases replied successfully and the serial log showed the cartridge starting and
  no later setup lines; pressing keys and reading its screen was not possible.
- The commands `esp32c6 key A` and `esp32c6 upload ... --command run` showed the
  cartridge in place of RUN CARTRIDGE on both targets.
- A cartridge's own `prg32_text_input` still waits for its player on both targets:
  only an open setup menu interrupts it.
- Control: firmware built from the previous commit stayed in RUN CARTRIDGE for both
  a `run` upload and `RUN` on QEMU, and in ABOUT for a `run` upload.

Not exercised: the Wi-Fi connection wait, the no-networks and enterprise-network
screens, the Store's found-URL and installed screens, and `/api/games/select`.
Those paths use the same check, and `tests/test_setup_takeover.py` fails when a
listed screen lacks it. A cartridge blocked inside its update, as in
`prg32_text_input`, holds the framebuffer, so `/api/screenshot.bmp` returned no
image on the ESP32-C6 until it continued.

The tests wrote only `cart7`, which was backed up with `esptool read_flash` and
restored; all eight slots were compared with the backup and are identical. NVS
listed the same 87 entries afterwards.

### 2026-10-30: keys C, D, L and R

The KEY message and HELLO `keys` gained `C` and `D` (buttons added earlier the
same day, which had been left out of the table) and the new left and right
bumpers `L` and `R` (`PRG32_BTN_L` = bit 9, `PRG32_BTN_R` = bit 10). The change
is additive and keeps `prg32-io-1.0`. `tests/test_key_protocol.py`, which
failed before because C and D were missing, passed, and the ESP32-C6
(`breadboard2`) and QEMU firmware built. The new keys were not sent to a
running board or emulator in this revision, and no cartridge slot was written.

### 2026-10-30: key commands

The KEY message, the `keys` HELLO capability and field, and the `esp32c6 key`
and `qemu key` commands were added. Firmware built from this revision for
ESP32-C6 (`prototype1`) on `/dev/cu.usbmodem1101` and for Espressif QEMU on
`socket://127.0.0.1:5555` passed the same 30 checks on both targets: HELLO,
`store`, `run`, press and automatic release, long hold, release of named and of
all keys, the defaults, `SELECT`, every refusal, release on `RUN` and on an upload,
refusal during an upload, a corrupt frame, an abandoned upload, reconnection,
and the A+B+DOWN restart.

Effect on the running program, compared on the screen:

- Input Tester, on the ESP32-C6 through `/api/screenshot.bmp` and on QEMU through
  the panel framebuffer: an idle screen changed no pixels, each of the seven
  keys changed the same 523 pixels and the screen returned to idle on release,
  and A+B changed 1,095 and showed `Multiple keys registered`. The screenshot
  reports the frame the firmware drew; the panel itself was not photographed.
- The [key gameplay check](../../tests/key_gameplay/README.md), a deterministic
  game played only with key commands, passed 29/29 on both targets, at about 127
  ms per frame on the ESP32-C6 and 33 ms on QEMU. Every press was exactly one move,
  including 20 presses of 1 ms, and a 2 s hold covered 21 frames on the ESP32-C6.
- Setup menu: DOWN DOWN moved the cursor and UP UP restored the same screen
  exactly on QEMU; on the ESP32-C6 A entered a submenu and B returned, seen in
  the serial log, and the cursor moved in the screenshot.
- Cartridges: see
  [Store key check](../cartridge_store/cartridge_store.md#store-key-check-2026-10-30).

Known limit at this revision, older than this message and
[fixed the same day](#2026-10-30-setup-screens-give-way-to-a-cartridge): the
setup menu left for a cartridge only from its top level. A `run` upload finished
while `cartridge_picker` (RUN CARTRIDGE) was open loaded the cartridge but left
that menu on screen, and keys then went to the menu.

All 32 CartridgeStore cartridges were run on both targets with the same check.
The tests wrote only `cart7`, which was backed up with `esptool read_flash` and
restored afterwards; `cart0` to `cart6` were compared and are unchanged. In NVS
only Wi-Fi driver and PHY calibration entries changed.

### 2026-10-30: Wi-Fi messages

WIFI_SCAN, WIFI_SET, and WIFI_FORGET were added, and HELLO advertises the
`wifi` capability. Exercised on the ESP32-C6 prototype on
`/dev/cu.usbmodem101` with `python3 -m prg32 esp32c6 wifi-scan`, `wifi-set`,
and `wifi-forget`:

- scan while connected listed the visible networks with the stored one marked,
  without dropping the connection;
- joining a network that does not exist replied `NO AP FOUND` and the board
  returned to its previous network;
- forgetting an unknown SSID was refused; forgetting the network in use
  switched the board to access-point mode and left no stored network;
- setting the network again joined it, and after a reset the board rejoined it
  on the first attempt;
- uploads, a corrupted payload, a bad frame, and `run` behaved as before.

On QEMU HELLO omits `wifi` and the three messages reply
`Wi-Fi is not available in this build`. The four-network limit and switching
to another stored network at boot were not exercised on hardware: only one
joinable network was available.

### 2026-10-29: heap reduction, payload validation, and whole frames

The receiver now runs the full cartridge validation, including the payload
CRC stored in the header, on the flash-mapped image at UPLOAD_END; HELLO
reports `heap_free` and `heap_largest`; the ESP32-C6 transmit ring shrank to
1,024 bytes; and reply frames are written whole, with the console routed
through the protocol driver. Before this change a completed PerformanceTest
result could not be read on the ESP32-C6: console log lines, written straight
to the USB Serial/JTAG FIFO, were inserted inside the 5,133-byte RESULT_DATA
frame and broke its CRC. The prototype's setup menu logs an RMT flush timeout
about every 140 ms, which made this frequent.

Firmware built from this revision for ESP32-C6 (`breadboard1`) and QEMU was
exercised with HELLO, `store`, `run`, and `performance` uploads, an image
with a correct transport CRC but a corrupted payload, an oversize image, a
frame with a bad CRC, repeated `RUN` switches, and reconnection.

- ESP32-C6 prototype on `/dev/cu.usbmodem101` and Espressif QEMU on
  `socket://127.0.0.1:5555`: the corrupted payload was rejected with
  `cartridge payload CRC mismatch` and the slot was left erased; the oversize
  image was refused before erasing; the bad frame did not disturb the
  following HELLO; every other request succeeded.
- The completed PerformanceTest result (5,129 bytes on ESP32-C6, 5,062 bytes on
  QEMU) was read intact six times in a row on the board while the setup menu
  kept logging, and console logs still reached the USB port.
- All 32 cartridges published on the CartridgeStore were run on both targets;
  see [Store compatibility check](../cartridge_store/cartridge_store.md#store-compatibility-check-2026-10-29).
- The tests wrote `cart6` and `cart7`; both slots were backed up with
  `esptool read_flash` beforehand and restored afterwards.

### 2026-10-28: robustness and throughput revision

Firmware built from this revision for ESP32-C6 (`breadboard1`) and QEMU, then
exercised with an end-to-end script covering HELLO, a corrupt frame, debug
refusal, `store` and `run` uploads (including while a cartridge was running),
a duplicated chunk, an out-of-order chunk, an abandoned upload, reconnection,
and a PerformanceTest upload with result retrieval.

- ESP32-C6 prototype on `/dev/cu.usbmodem101`: 15/15 checks passed. The
  abandoned upload timed out after 10 s, erased `cart5` and returned to setup;
  opening and closing the port no longer restarted the firmware.
- Espressif QEMU on `socket://127.0.0.1:5555`: 15/15 checks passed, with
  screenshots of the progress screen, the refreshed setup menu after `store`,
  and the timeout returning to setup.
- Throughput for the 23,863-byte DeviceDemo on ESP32-C6: 6.7 s before the
  revision (1 KiB chunks), 1.7 s after (about 50 KiB/s, of which 1.2 s is the
  intentional result hold). UPLOAD_BEGIN fell from 3.6–8.8 s to 0.25 s because
  only the needed sectors are erased, and the host no longer waits for the
  0.2 s serial timeout on every reply.

PerformanceTest retrievals reported their valid pre-completion state
(`running`); no completed interactive benchmark result is claimed.

### 2026-10-27: initial protocol

DeviceDemo and PerformanceTest were uploaded on ESP32-C6, QEMU, and PRG32-Qt
on Apple Silicon macOS (four CTest targets and documentation checks passed in
PRG32-Qt). That run did not detect the connection-time reset described under
[Modem-control lines](#modem-control-lines).
