# PRG32 Unified Tooling

The PRG32 project ships with a unified Python package, `prg32`.

You run the tooling as a module via Python:
```bash
python3 -m prg32 <command> [subcommand] [options]
```

> [!TIP]
> The PRG32 CLI supports command and subcommand abbreviations! You can type unique prefixes instead of full names. For example, `python3 -m prg32 e b` is equivalent to `python3 -m prg32 esp32c6 build`.
## Main Commands
- `esp32c6`: ESP32C6 SoC tasks
- `esp32p4`: ESP32-P4 bring-up tasks (not a supported target yet)
- `qemu`: QEMU emulator tasks
- `cartridge`: Cartridge tasks (build, summary, etc.)
- `python`: PRG32 Python tasks (new, check, to-c, to-asm, build)
- `abi`: ABI tooling tasks
- `store`: CartridgeStore and metadata tasks
- `doctor`: Check local toolchain prerequisites
- `test`: Run the Python unit tests and the QEMU smoke test
- `save-matrix`: Copy a test save along every directed pair of running targets and check each copy
- `runtime`: Print runtime linker information
- `debug`: Control an optional PRG32-QT debugger over its device HTTP API
- `pins`: List available pin setup possibilities

## ESP32C6 SoC Tasks (`esp32c6`)
All commands interacting with physical ESP32-C6 hardware fall under the `esp32c6` group.

### Firmware Operations
- `build`: build the ESP32C6 firmware. Cleans `./sdkconfig` and `build-esp32c6/sdkconfig` before configuring to guarantee local default configurations (`profiles/sdkconfig.defaults.local`) are always applied. Use `-k` / `--keep-sdkconfig` (or `--no-erase-sdkconfig`) to disable erasing `sdkconfig` files and preserve existing manual menuconfig changes. Use `-p <name>` / `--pin-profile <name>` (or `--pins <name>`) to select the hardware pin configuration profile (e.g. `breadboard1`, see [PRG32 Profiles](profiles.md#hardware-pin-profiles)). You can see all available pin setup possibilities with `python3 -m prg32 esp32c6 pins`. If no pin profile is supplied and no Custom Profile is configured in `sdkconfig`, the build command will fail fast. Use `-s` / `--skip-target` to decrease compilation time if the ESP32C6 target was already set (e.g. from a previous build). Use `-d` / `--debug` for debug profiles and `-e` / `--enable-heap-tracking` for heap task tracking.
- `flash`: flash the ESP32C6 image. Does not do anything when a cartridge is running!
- `pins`: list available pin setup possibilities discovered in `profiles/` (e.g. `breadboard1`).
- `erase-flash`: erase flash of ESP32C6. It is sometimes useful to completely erase the flash for debugging purposes.
    - `reset`: erase flash and re-flash. Combination of `erase-flash` and `flash`, for convenience. Erases `./sdkconfig` and `build-esp32c6/sdkconfig` (disable with `-k` / `--keep-sdkconfig` / `--no-erase-sdkconfig`).
- `memory`: get static and dynamic memory analysis of the ESP32C6 SoC (See [docs/memory.md](/docs/hardware/memory.md)
### Upload & Run Cartridges
- `upload`: upload over HTTP with `--url`, or otherwise through the running-device
  protocol. The protocol supports native USB and `socket://HOST:PORT` emulator
  endpoints, requires no reset or upload mode, and accepts
  `--command store|run|debug|performance`. See the
  [device protocol](../software/usb_protocol.md). Browsers use the same
  protocol; see [Web-to-USB cartridge deployment](../software/web_usb_deployment.md).
- `run`: run a stored slot over HTTP or the device protocol. `--debug` requests
  instruction debugging on PRG32-Qt; physical firmware reports it unsupported.
- `ports`: list the connected ESP32-C6 boards and, separately, the other serial
  ports, which cannot receive cartridges.

`upload`, `run`, `performance`, `key`, and the `wifi-*` and `save-*` commands find the board themselves when
neither `--url` nor `--port` is given: they use the only serial port that reports
the ESP32-C6 native USB ID (`303A:1001`), on Windows, Linux, and macOS alike.
With no board connected they explain the usual causes; with several boards they
list them and stop, so a lab bench with many boards needs `--port`. An explicit
`--port` is always used as given. The ID identifies the connector labelled USB;
the UART bridge connector is never chosen because the protocol does not run
there.

### Firmware Tools
These scripts are used to prepare and flashing single-file firmwares. They are useful to run legacy firmware for debugging purposes or to share modified versions of the firmware.

- `prepare-firmware`: prepare a single-file legacy PRG32 firmware image for publishing. Use `-k` / `--keep-sdkconfig` / `--no-erase-sdkconfig` to disable erasing sdkconfig files.
- `flash-firmware`: flash a published single-file legacy PRG32 firmware image
### Utilities
- `performance`: download the latest in-RAM Performance Test JSON over HTTP or
  through `--port`, so measurements remain available without a network.
  Results contain paired RGB565/indexed measurements; preserve `color_mode`
  when filtering or exporting case summaries. See
  [Performance Test Guide](/docs/performance_test.md) for the complete workflow
  and [Performance Metrics](/docs/measurement/metrics_api.md) for fields.
- `screenshot`: Get screenshot of ESP32C6 over HTTP.
- `wifi-scan`, `wifi-set`, `wifi-forget`: list the networks a running board can
  see and the ones it stores, store and join a network, or erase a stored one,
  over `--port`. `wifi-set` reads the password from a hidden prompt or
  `--password-stdin`, never from the command line. See
  [Stored Networks](network.md#stored-networks).
- `key`: press controller keys on a running board over `--port`, for testing a
  cartridge or the setup menu without touching the buttons. `key UP UP A` presses
  three keys in turn, `key A+B` presses two together, `--hold-ms` and `--gap-ms`
  set the timing, and `--release` ends a long press early. See
  [Key messages](../software/usb_protocol.md#key-messages).
- `type TEXT [--enter] [-e]`: type text for
  [`prg32_read_key()`](../software/abi.md#typed-keys) on a running board over
  `--port`, as a keyboard would; several arguments are joined with spaces.
  `--enter` types Enter afterwards, `-e` reads `\n`, `\t`, `\b`, `\e`
  (Escape), `\\` and `\xHH`. Long texts go in pieces of 32 characters;
  the command waits up to `--wait` seconds (10) for the cartridge to read a
  full queue. Presses no button. `--url http://<board>` types over HTTP
  instead ([`POST /api/type`](../software/api.md#typed-text)). See
  [Type messages](../software/usb_protocol.md#type-messages).
- `input-trace [--script FILE] [--expected FILE] [--slot cart7] [--out FILE]`:
  builds the trace cartridge, runs it in `--slot` (overwriting that slot), and
  plays a script of KEY presses and TYPE text. It then compares what the
  cartridge read, and the game state it computed, with the expected trace;
  exits with 1 on a difference. `--url http://<board>` runs it over HTTP
  instead ([over HTTP](../software/input_trace.md#over-http)). See
  [Input Trace](../software/input_trace.md).
- `save-list`, `save-export`, `save-import`, `save-delete`: copy cartridge
  saves between a running board and `.prg32sav` files over `--port`, whether
  or not a cartridge is running. `save-list` shows every save with its
  application identity and slot (`--app` keeps one application);
  `save-export --app name:Pong --slot 0` writes one file, `--all --out-dir DIR`
  backs up every save; `save-import FILE...` stores files, replacing the same
  application's slot; `save-delete --app ... --slot N` removes one. A save
  exported from one PRG32 imports on any other. With `--url` instead of
  `--port` they use the board's HTTP API ([Saves](../software/api.md#saves)).
  `save-list` also prints the [store counters](../software/save_abi.md#store-counters).
  See [Export and Import](../software/save_abi.md#export-and-import).

```bash
python3 -m prg32 esp32c6 save-list
python3 -m prg32 esp32c6 save-export --all --out-dir saves/
python3 -m prg32 esp32c6 save-import saves/name_Pong.slot0.prg32sav
python3 -m prg32 esp32c6 save-import --url http://<board> saves/name_Pong.slot0.prg32sav
```
- `save-faults`: checks the save store on the board's own flash (Phase F
  increment 3, [on real flash](../software/save_abi.md#on-real-flash)). It
  writes 16 KiB saves for two test applications (`org.prg32.savefaults.a` and
  `.b`, slots 0 to 2) until the store compacts `--compactions` times (default
  3) and reports how long a commit, an erase, and a compaction take; then
  `--resets` times (default 8) it sends the write that compacts and resets the
  chip at delays from 0 to `--window-scale` (default 1.5) times the time that
  write needs, and after each reboot checks that every test save reads its
  old or its new value and every other save is unchanged byte for byte, and
  that the next write is taken. The resets must land on both sides of the
  commit (some saves old, some new), or the run fails. It deletes the
  test saves at the end. Over the device protocol (`--port`), RTS on the same
  port resets the chip; over HTTP (`--url`), `--reset-port` names the USB-UART
  bridge whose RTS resets it (the `pcb1` board's `usbserial` port).
  `--backup-dir DIR` first copies every save on the board; `--out FILE`
  writes the timings and every reset as JSON. Each compaction erases a
  256 KiB bank (about a dozen in a default run), and the resets restart the
  board.

```bash
python3 -m prg32 esp32c6 save-faults --url http://<board> --reset-port /dev/cu.usbserial-XXXX --out c6.json
```
- `save-audio --url http://<board>`: checks that saving does not interrupt
  the sound (Phase F increment 4,
  [audio during a compaction](../software/save_abi.md#audio-during-a-compaction)).
  It reads the [output gaps](../software/audio_engine.md#output-gaps) of
  `/api/runtime` around an idle window (`--idle`, default 5 s) and around
  every write of the `save-faults` test saves until the store has compacted
  `--compactions` times (default 3), prints each compaction's time and how
  long the output played old sound, deletes the test saves, checks that the
  other saves are unchanged, and exits 1 when any window counted an underrun
  (since increment 8; the sound-end counter's late writes are printed as
  notes).
  `--stress` runs the [audio stress test](../software/audio_engine.md#board-stress-test)
  meanwhile (no cartridge may run). `--cartridge NAME` (or `--slot cartN`)
  instead runs a stored cartridge meanwhile, as `soak` does (increment 7):
  selecting its slot writes none, the test also fails when the cartridge was
  unloaded or reloaded or its MOD song stood still, and the cartridge keeps
  running afterwards. `--out FILE` keeps every window as JSON.
  HTTP only; no reset and no cartridge slot written.

```bash
python3 -m prg32 esp32c6 save-audio --url http://<board> --out c6_audio.json
python3 -m prg32 esp32c6 save-audio --url http://<board> --cartridge MODDemo --compactions 10
```
- `save-wear`: measures how much a stream of save writes wears the board's
  flash (Phase F increment 10, [flash wear](../software/save_abi.md#flash-wear)).
  It prints the store's erase count since its format (from the bank
  generation), then writes a test save (`org.prg32.savewear`, slot 0) of
  `--size` bytes (default 16 KiB) `--writes` times (default 150, about ten
  compactions at 16 KiB) as fast as the link allows, counts the writes
  between compactions, and checks them against the store's rule. It projects
  the erase cycles per sector and hour, and the time to `--endurance` cycles
  (default 100,000, the usual SPI NOR rating; check the chip's datasheet),
  for each `--rate` writes per second (default 60, 1 and 1/60). It deletes
  the test save and exits 1 when an interval differs from the rule, fewer
  than two compactions happened, or another save changed. Over `--port` or
  `--url`; no reset and no cartridge slot written. Each compaction erases
  one 256 KiB bank. Each write has a new schema and payload, so the store
  never skips it. `--same` (increment 11) writes one unchanged save instead:
  the store must skip every write after the first (its `skipped` counter)
  and never compact. `save-list` prints the `skipped` counter, and the
`busy` counter of cartridge writes refused as too soon (increment 12,
[minimum time between writes](../software/save_abi.md#minimum-time-between-writes));
`save-wear` writes through host imports, which that limit does not apply to.
Since Phase F increment 14 it prints the board's uptime and last
[reset reason](../software/api.md) before and after the run: a run during
which the board restarted fails and names the reason, and when a run stops
because the board stopped answering, it waits up to 60 s for the board and
says whether, and why, it restarted.

```bash
python3 -m prg32 esp32c6 save-wear --url http://<board> --out c6_wear.json
python3 -m prg32 esp32c6 save-wear --url http://<board> --size 1024 --writes 600
python3 -m prg32 esp32c6 save-wear --url http://<board> --same --writes 200
```
- `save-limits` (QEMU, the C6 and the P4): checks the save store's limits on
  the target's own store (Phase F increment 15,
  [a full store](../software/save_abi.md#a-full-store)): 13 malformed
  containers sent without the host's own check, each refused with its
  reason and no flash work (the `appends`, `compactions` and `failures`
  counters and the bank end unchanged); the 64 KiB quota to the byte; a
  store filled to the byte with 16 KiB saves and one save of exactly the
  bytes left, which must refuse a 16 KiB and a 0-byte save and still delete
  (`full_deletes`); and the 64-save limit. Its test saves belong to
  `org.prg32.savelimits.*` and are deleted at the end; every other save must
  be unchanged. It needs no cartridge, writes no cartridge slot and makes no
  reset; a run costs about seven compactions. On firmware before increment
  15 it skips the full store, since such firmware could not delete from it.
  `save-list` prints `full_deletes` when it is not 0.

```bash
python3 -m prg32 qemu save-limits
python3 -m prg32 esp32c6 save-limits --url http://<board> --out c6_limits.json
python3 -m prg32 esp32p4 save-limits --port PORT
```
- `audio-selftest`: the firmware renders the audio engine's self-test
  scenarios and the command compares each output's SHA-256 with
  `tests/golden/vectors.json`, over HTTP (`--url`) or the device protocol
  (`--port`); it exits 1 when one differs, and `--out FILE` keeps the reply
  and the comparison as JSON. No cartridge may be running; the console is
  silent for a few seconds. See
  [Board PCM Self-Test](../software/audio_engine.md#board-pcm-self-test).

- `audio-stress`: the firmware's audio stress driver keeps every voice busy,
  the scheduled-call queue full and the MOD player at its channel count for
  `--seconds` (1 to 600, default 60); the command polls the run over HTTP
  (`--url`) or the device protocol (`--port`), checks underruns, the longest
  buffer, the audio task's CPU share, the engine rate, the stacks and the heap
  against its limits, and exits 1 when one is not met. `--load-url URL`
  fetches `/api/screenshot.bmp` from that board back to back during the run;
  Ctrl-C stops the run; `--out FILE` keeps the reply and the checks as JSON.
  No cartridge may be running. See
  [Board Stress Test](../software/audio_engine.md#board-stress-test).

- `soak`: runs a stored cartridge (`--cartridge NAME`, MODDemo by default, or
  `--slot cartN`) for `--minutes` (default 30) while it presses keys over
  [`POST /api/key`](../software/api.md#controller-keys) (`--keys`, default
  `START,LEFT,RIGHT,UP,DOWN,B`, one every `--key-interval` seconds), fetches
  `/api/screenshot.bmp` back to back (`--no-load` turns it off), and polls
  `/api/runtime` every `--poll` seconds. It checks underruns, the engine rate,
  the frame rate, the heap, restarts, and that every key and nearly every
  request got through, and exits 1 when a limit is not met. `--log FILE`
  keeps every poll (JSON lines), `--out FILE` the summary and the checks.
  HTTP only (`--url`); selecting the slot writes none; the cartridge keeps
  running afterwards. See
  [Board Soak Test](../software/audio_engine.md#board-soak-test).

```bash
python3 -m prg32 esp32c6 audio-selftest --url http://<board>
python3 -m prg32 esp32c6 audio-stress --url http://<board> --load-url http://<board> --seconds 120
python3 -m prg32 esp32c6 soak --url http://<board> --minutes 30 --log soak.jsonl --out soak.json
```
## ESP32-P4 Bring-Up Tasks (`esp32p4`)
The ESP32-P4 is in bring-up and not supported yet; what works is listed in
[ESP32-P4](esp32p4.md).

- `build`: build the ESP32-P4 firmware into `build-esp32p4/`, with the same
  `-s`, `-k`, `-d`, and `-p` options as `esp32c6 build`. The default pin
  profile is `p4devkit1`; ESP32-C6 profiles are refused (and
  `esp32c6 build` refuses `p4devkit1`).
- `flash --port PORT`: flash bootloader, partition table, and firmware through
  the board's USB-UART bridge (`--flash-baud`, default 921600; `--monitor`).
  Cartridge slots, scores, and saves are kept.
- `ports`: list serial ports, marking WCH CH343 bridges like the DEV-KIT's.
- `upload`, `run`, `key`, `type`, `input-trace`, `save-list`, `save-export`,
  `save-import`, `save-delete`, `save-faults`: the `esp32c6` device protocol commands, with `--port`
  required because the bridge cannot be found automatically (or `--url` for
  the save commands; `save-faults --port` resets the chip through the same
  bridge).
- `save-audio`: as on `esp32c6`, over HTTP (`--url`).
- `audio-selftest`, `audio-stress`: as on `esp32c6`, with `--port PORT` or
  `--url`.
- `soak`: the soak test of `esp32c6`, over HTTP (`--url`).
- `input-latency --url URL [--seconds 30] [--min-interfaces 3] [--out FILE]`:
  reads `GET /api/input/latency`, waits while you use the USB devices, reads
  it again, and prints the window's report decode time, time to the first
  read, and report interval (count, mean, p50, p95, p99, largest); exits with
  1 when no report changed the input, the decode p95 is 5 ms or more, or
  fewer HID interfaces were open at once than asked
  ([input latency](../hardware/usb_keyboard_mouse.md#input-latency)). ESP32-P4
  only.
- `input-hotplug --url URL [--slot cart7] [--cycles 3] [--step-seconds 120]`:
  runs the input trace cartridge in `--slot` (overwriting it) and prompts you
  to hold a button, unplug the USB device while holding it, plug it back in,
  and press a button; checks that the unplug released the button and nothing
  else, that the same interfaces opened again, and that no open failed
  ([hotplug](../hardware/usb_keyboard_mouse.md#hotplug)). ESP32-P4 only.
- `connectivity --url URL --port PORT [--slot cart7] [--seconds 30] [--out FILE]`:
  runs the input trace cartridge in `--slot` (overwriting it), loads Wi-Fi
  with screenshots and the USB-UART bridge with HELLO requests, first with
  the USB device untouched and then while you use it, and checks that all
  three links worked without errors and the cartridge read the USB input
  ([Wi-Fi and USB together](../hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together)).
  ESP32-P4 only.
- `input-keys --url URL [--slot cart7] [--step-seconds 120]`: runs the input
  trace cartridge in `--slot` (overwriting it) and asks you for keyboard keys
  one step at a time (Escape, Delete, Caps Lock, US symbols with and without
  Shift, Tab, Backspace, Enter, the keypad), comparing the characters
  `prg32_read_key()` returned; exits with 1 when a step differs
  ([checking the keys](../hardware/usb_keyboard_mouse.md#checking-the-keys)).
  ESP32-P4 only.
- `input-mouse --url URL [--slot cart7] [--step-seconds 120]`: runs the mouse
  check cartridge in `--slot` (overwriting it) and asks you to move, click
  and turn the wheel of a USB mouse one step at a time, checking what
  `prg32_read_mouse()`, the input register and the stick axes gave; a left
  click skips the buttons and wheel a mouse does not have; exits with 1 when
  a step fails
  ([checking the mouse](../hardware/usb_keyboard_mouse.md#checking-the-mouse)).
  ESP32-P4 only.
- `ble {status,pair,forget} --url URL [--seconds 10] [--json] [--timeout 10]`:
  Bluetooth LE HID devices through `/api/ble`. `status` prints the host's
  state, bonds, open devices (by name) and counters (`--json` the raw
  reply); `pair` looks for a HID device in pairing mode for `--seconds` (1 to
  60), connects the strongest, and follows the status until it is connected
  (`PASS`), fails to open, or none was found (exit 1); `forget` disconnects
  every device and deletes every bond. No device address is printed
  ([Bluetooth LE HID](../hardware/ble_hid.md#pairing)). ESP32-P4 only.

```bash
python3 -m prg32 esp32p4 build
python3 -m prg32 esp32p4 flash --port /dev/cu.usbmodemXXXX
python3 -m prg32 esp32p4 upload game.prg32 --port /dev/cu.usbmodemXXXX --command run
```

## QEMU Emulator Tasks (`qemu`)
- `build`: build QEMU and generate the flash image. Cleans `./sdkconfig` and `build-qemu/sdkconfig` before configuring to guarantee local default configurations (`profiles/sdkconfig.defaults.local`) are always applied. Use `-k` / `--keep-sdkconfig` (or `--no-erase-sdkconfig`) to disable erasing `sdkconfig` files and preserve existing manual menuconfig changes. Use `-s` / `--skip-target` to decrease compilation time if the QEMU target chip was already set (e.g. from a previous build).
- `run`: run the QEMU emulator environment
- `upload`: upload a cartridge to QEMU. `--cart-ram-kib` sets the executable
  RAM limit; by default it is read from the `sdkconfig` next to the flash
  image (`build-qemu/sdkconfig`), else 128 KiB
  (see [PRG32 Profiles](profiles.md#matching-host-tools-to-the-profile)).
- `--chip esp32c3|esp32c6` (on `build`, `run`, and `upload`): the QEMU
  machine, `esp32c3` by default. `esp32c6` builds into `build-qemu-esp32c6/`
  and runs the patched QEMU named by `PRG32_QEMU`; see
  [ESP32-C6 machine](qemu.md#esp32-c6-machine).
- `key`: press controller keys on the running emulator, like `esp32c6 key`;
  `--port` defaults to `socket://127.0.0.1:5555`.
- `type`: type text for `prg32_read_key()` on the running emulator, like
  `esp32c6 type`; `--port` defaults to `socket://127.0.0.1:5555`.
- `input-trace`: the input trace of `esp32c6` on the running emulator
  ([Input Trace](../software/input_trace.md)); `--port` defaults to
  `socket://127.0.0.1:5555`.
- `save-list`, `save-export`, `save-import`, `save-delete`: the save commands
  of `esp32c6` for the running emulator, `--port` defaulting to
  `socket://127.0.0.1:5555`. Saves exported from QEMU import on a board and
  back.
- `audio-selftest`: the audio self-test of `esp32c6` on the running emulator,
  over the device protocol (`--port` defaulting to `socket://127.0.0.1:5555`).
- `audio-stress`: the audio stress test of `esp32c6` on the running
  emulator, over the device protocol; the timing checks are reported as n/a
  because QEMU has no I2S output.

Two interactive helpers wrap `cartridge build` and QEMU staging for the
graphics versions of the example games in `examples/games/`:

- `python3 -m prg32.qemu.load_cart <game>|list`: build one game and stage it
  into `build-qemu/qemu_flash.bin`.
- `python3 -m prg32.qemu.start`: a menu that builds, stages, and runs a game.

Both call `inject_cartridge()` in `prg32/qemu/upload_qemu.py`, the same
validation and staging code used by `qemu upload`.

Checked-in cartridge preview videos are recorded from real QEMU execution with
`python3 tools/capture_cartridge_previews.py`. See
[QEMU Screen Emulator](qemu.md#recording-cartridge-previews) for prerequisites,
playfield cropping, UART audio capture, and regeneration details.

For a complete workflow of making a cartridge run on QEMU, see [docs/qemu.md](qemu.md).
## Cartridge Tasks (`cartridge`)
- `build`: build a portable ABI-table `.prg32` cartridge from assembly or C
  source code. Firmware-specific build options are rejected. `--cart-ram-kib`
  sets the executable RAM limit (default 128; use 64 or 32 for a smaller profile,
  see [PRG32 Profiles](profiles.md#matching-host-tools-to-the-profile)).
- `summary`: print the PRG32 cartridge summary (ABI, feature bits, etc.)

For detailed instructions and examples on building cartridges, see [docs/cartridges.md](/docs/software/cartridges.md).

## PRG32 Python Tasks (`python`)
Write cartridges in PRG32 Python, the typed Python subset shared with the
PRG32-Construction-Kit. The SDK reads `game.py` as text (it never runs it),
translates it into commented C or RISC-V assembly, and builds that with the
`cartridge build` code path.

- `new`: write the starter `game.py`.
- `check`: list problems with their line and column (`--json` for tools).
- `to-c` / `to-asm`: write the generated C or assembly.
- `build`: write the generated source beside the cartridge and build a portable
  `.prg32` (`--asm` builds from the assembly).

`python3 -m prg32 p` is ambiguous (`pins`, `python`); type at least `py`. See
[PRG32 Python](../software/python_language.md#commands) for every option.

## ABI Tooling Tasks (`abi`)
The `abi` command manages the `prg32_abi.json` definition and the generated code stubs (`prg32_abi_index.h`, `prg32_abi_hash.h`, etc.).

- `gen`: generate PRG32 portable cartridge ABI C headers (e.g. `prg32_abi_index.h`) from the `prg32_abi.json` definition.
- `check`: verify that the generated PRG32 ABI C headers perfectly match the current `prg32_abi.json` (typically used in CI to ensure developers didn't forget to run `gen`).
## CartridgeStore and Metadata Tasks (`store`)
Interactions with CartridgeStore (metadata attachment, discovery, publishing) are grouped under the `store` command.

- `attach-metadata`: append or replace a PRG32META metadata trailer
- `inspect-metadata`: print the PRG32META trailer summary for a cartridge
- `discover`: find local CartridgeStore instances with mDNS
- `list`: list cartridges from a CartridgeStore
- `download`: download a cartridge from a CartridgeStore
- `publish`: build and publish a cartridge bundle
- `pack-bundle`: pack a flat CartridgeStore zip bundle
- `publish-bundle`: publish a CartridgeStore zip bundle
## Diagnostic Tasks
- `doctor`: check local toolchain prerequisites, and report any ESP32-C6
  connected on a native USB port (informational; a missing board is not a failure)
- `runtime`: print runtime linker information
- `test`: run the Python unit tests in `tests/`, then the QEMU smoke test
  (`prg32/qemu/smoke_test.py`). The smoke test runs `qemu build`, builds the
  pong demo cartridge and stages it in `cart0`, starts QEMU with an SDL window
  and no monitor, waits up to 60 s for the firmware to answer HELLO on
  `socket://127.0.0.1:5555`, uploads pong again with `run`, checks that its
  frames advance (a pressed LEFT must have been read and released a second
  later, since HELLO and uploads are answered even when the main loop is
  stuck), and closes QEMU.
  It needs no terminal, so it also runs from scripts, but it needs a desktop
  session for the SDL window (on a headless Linux machine, use `xvfb-run`; see
  [CI](../software/cartridges.md#continuous-integration-and-delivery-artifacts))
  and a free port 5555 (close any running QEMU first). Any failed step stops it with exit code 1; QEMU's own output is in
  `build-qemu/smoke_qemu.log`. It refuses an Espressif QEMU release older
  than `esp-develop-9.2.2-20260417` before building, because those releases
  lose interrupts and make it fail at random; set `PRG32_QEMU` to a newer one
  ([QEMU release](qemu.md#2-qemu-release)). `--unit-only` stops after the unit tests: use it
  when checking a change that does not need the emulator, since the QEMU build
  is most of the run time. `prg32 test` checks the ESP32-C3 machine;
  `python3 -m prg32.qemu.smoke_test --chip esp32c6` runs the same smoke test on
  the [ESP32-C6 machine](qemu.md#esp32-c6-machine), and also checks that HELLO
  names the chip.
- `save-matrix`: checks every directed save transfer between running
  targets (Phase F increment 9,
  [every directed transfer](../software/save_abi.md#every-directed-transfer)).
  Give each target as `--target NAME=ENDPOINT`, two to nine of them: an
  `http://<board>` URL (the board's HTTP API), `socket://127.0.0.1:5555` (a
  QEMU machine), or a serial port (the device protocol). It makes one test
  save per target on the host (application `org.prg32.savematrix`, slot =
  the target's number; the first holds 16 KiB, the second nothing), imports
  it on its target and exports it again, then imports that export on every
  other target and exports it from there. Each export must equal what was
  imported except the sequence and the CRC, which the receiving console
  sets. It refuses a target that already holds saves of the test
  application, deletes the test saves at the end, and fails when another
  application's saves are not listed exactly as before. `--out FILE` writes
  every step as JSON. No cartridge slot is written; a running cartridge
  keeps running.

```bash
python3 -m prg32 save-matrix --target qemu=socket://127.0.0.1:5555 \
    --target c6=http://<board> --target p4=/dev/cu.usbmodemXXXX --out matrix.json
```
- `debug`: query state or send `enable`, `disable`, `pause`, `step`, `resume`,
  and playback `speed` commands to PRG32-QT. See the
  [Web API reference](../software/api.md#prg32-qt-optional-debugger-api).

## ESP-IDF build speed

Most of a validation run is spent compiling the firmware. Two things shorten it:

- **ccache.** When `ccache` is installed (for example `brew install ccache`),
  the PRG32 CLI sets `IDF_CCACHE_ENABLE=1` for every `idf.py` it starts, so a
  rebuild reuses compiled files even after `esp32c6 build` deletes
  `build-esp32c6/`. Set `IDF_CCACHE_ENABLE=0` to turn it off. `idf.py` records
  the choice in the build directory, so when you call `idf.py` yourself on a
  PRG32 build directory, pass `--ccache` too (or export `IDF_CCACHE_ENABLE=1`);
  a call without it switches ccache off there and recompiles everything.
- **Incremental builds.** `esp32c6 build -s -k` (and `qemu build -s -k`) skips
  the target setup, which deletes the build directory, and keeps the existing
  sdkconfig, so only the changed sources are compiled. Use it only when no
  `Kconfig`, `profiles/*` or `sdkconfig*` file has changed since the last build
  and that build used the same pin profile; otherwise the kept sdkconfig does
  not match the source. Run a full build in every other case.

## Stand-alone firmware flasher

[`tools/prg32_flash_release.py`](../../tools/prg32_flash_release.py) downloads a
firmware release from GitHub and flashes it without ESP-IDF or this SDK; it is
a single file, also attached to every release. Release builds are packaged by
[`tools/prg32_firmware_release.py`](../../tools/prg32_firmware_release.py) in
`.github/workflows/release.yml`. See [Firmware Releases](firmware_releases.md).

## GitHub Actions artifacts

The repository workflow builds all six in-tree cartridges with the same unified
CLI used locally. Every successful pull request or push to `main` or
`development` exposes separate downloadable cartridge artifacts for
ESP32-C6 and QEMU. Blackjack and DeviceDemo also include Store bundles. See the
[cartridge CI/CD documentation](../software/cartridges.md#continuous-integration-and-delivery-artifacts)
for validation and retention details.

*(More details will be provided with `--help` on a need basis, e.g., `python3 -m prg32 cartridge build --help`)*
