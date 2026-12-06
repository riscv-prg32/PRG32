# Input Trace

The input trace plays one scripted input sequence on a running PRG32 and
checks two things: which input the cartridge reads, and the game state the
cartridge computes from it. The same script must give the same trace on
every target. That is the exit criterion of
[Phase E](../roadmap/unified_platform_plan.md#phase-e-input): "same input
trace and game state across all five targets". This page covers the three
firmware targets, ESP32-C6, ESP32-P4 and QEMU. PRG32-Qt and PRG32-iOS run
the same cartridge in their own repositories (see
[Five Targets](#five-targets)).

## Run It

Start the target and pick a slot you can overwrite. The command builds the
trace cartridge, uploads it to `--slot` (`cart7` by default) and runs it.
Then it plays the script, reads the cartridge's save back and compares the
trace:

```bash
python3 -m prg32 qemu input-trace
```

```bash
python3 -m prg32 esp32p4 input-trace --port /dev/cu.usbmodemXXXX
```

```bash
python3 -m prg32 esp32c6 input-trace --port /dev/cu.usbmodemXXXX
```

```bash
python3 -m prg32 esp32c6 input-trace --url http://<board> --slot cart5
```

The build needs the ESP-IDF RISC-V toolchain (`source $HOME/esp-idf/export.sh`).
`--cartridge FILE` takes a trace cartridge that is already built instead.
`--out FILE` also writes the trace to a file. `--keep-save` keeps the
cartridge's save on the device; by default the command deletes it.

The command exits with 0 when two things hold:

- the trace equals [`tests/input_trace/default.expected.txt`](../../tests/input_trace/default.expected.txt);
- the cartridge's game state equals what the recorded events give when replayed.

When the trace differs, it prints a diff. A target needs the
[KEY](usb_protocol.md#key-messages) and [TYPE](usb_protocol.md#type-messages)
messages. TYPE arrived in Phase E increment 5.

### Over HTTP

`--url http://<board>` runs the same trace over the board's
[HTTP API](api.md) instead of the device protocol. It is for a board that
the computer reaches only over Wi-Fi, such as an ESP32-C6 whose native USB
pins carry buttons. The command uses these routes:

| Step | Device protocol | HTTP |
|---|---|---|
| Check the firmware | HELLO capabilities | the `GET /api` index lists `/api/key`, `/api/type` and the [save routes](api.md#saves) |
| Upload and run | upload with `run` | `POST /api/games?slot=`, then `POST /api/games/select?slot=` |
| Press keys | KEY | [`POST /api/key`](api.md#controller-keys) |
| Type | TYPE | [`POST /api/type`](api.md#typed-text) |
| Read and delete the save | save messages | [`GET /api/saves/export`, `POST /api/saves/delete`](api.md#saves) |

The script, the trace and the checks do not change. The board's HTTP server
must be running (see [typed text](api.md#typed-text)), and the firmware must
be from Phase E increment 10 or later: the command names an older one. QEMU
has no HTTP server outside multiplayer and setup, so it uses the device
protocol. On the ESP32-P4 give `--port` or `--url`.

## What the Cartridge Records

[`tests/input_trace/trace.c`](../../tests/input_trace/trace.c) is a portable
cartridge that requires the `read_key` feature (ABI 1.16). Every frame it
reads `prg32_input_read()`, `prg32_input_axis_x()`, `prg32_input_axis_y()`
and `prg32_read_key()`. It records two kinds of event:

- **input**: the register or an axis changed, so it keeps the new register
  and both axes;
- **key**: a typed key was read.

A tiny game runs on these events only, never on the frame count. A
direction that goes down moves a cursor one cell on a 16 x 8 grid; a move
off the grid counts as *blocked*. A going down scores 1 and B scores 2.
Typed characters build a line of text, Backspace removes the last one, and
Enter scores the line's length and clears it. Every event also goes into a
32-bit FNV-1a hash.

The cartridge keeps the first 128 events, the game state and the hash in
save slot 0. It writes the save each time an event is added. The firmware
refuses a changed write within a second of the slot's last one
(`PRG32_SAVE_ERR_BUSY`, see [Save ABI](save_abi.md)), so the cartridge
counts a write as saved only when it is accepted and tries a refused one
again on the next frames. The host reads the save back until two reads more
than a second apart agree, so the last events are in. The screen shows the
grid, the score, the event count and the text.

## The Trace

The trace has no frame numbers or times, so a fast target and a slow one
give the same lines:

```text
events 45
  1 input 002 RIGHT x=127 y=0
  2 input 000 none x=0 y=0
...
 33 key Enter
...
state cursor=(10,1) score=10 moves=11 blocked=1 submits=1 text='PRG32 ok' hash=0xa4a422dd
```

The tool also replays the events through a Python model of the same rules
(`replay()` in [`prg32/input_trace.py`](../../prg32/input_trace.py)). A game
state the events do not give is reported, even when no expected file is
used.

## Scripts

A script is a JSON file. Each step is one of these:

| Step | Effect | Wait after it |
|---|---|---|
| `{"key": ["LEFT", "UP"], "hold_ms": 150}` | Press the keys together with one KEY message (default hold 150 ms) | `hold_ms` + `gap_ms` |
| `{"type": "help\n"}` | Type the text with TYPE | `gap_ms` |
| `{"wait_ms": 500}` | Wait | — |

`gap_ms` (default 250) is set once for the whole script. Every step must give
the cartridge time to see the keys go down and come up. The KEY hold already
guarantees that a press is read in at least one frame
([remote keys](platform_port.md#input-rules)), so a hold of a frame or more
is enough.

[`tests/input_trace/default.json`](../../tests/input_trace/default.json)
covers several cases:

- single moves, a diagonal and a blocked move;
- A, B and A+B;
- LEFT+RIGHT, which cancel, so no event is recorded
  ([several sources](framework_manual.md#several-sources-at-once));
- a long START hold;
- typed text with Backspace, Enter, Tab and Escape (the game ignores Tab and
  Escape, but the trace still records them).

The comment at the top of the expected file shows how its state is worked out
by hand.

To try another script, pass `--script FILE`, and `--expected FILE` for its
expected trace. Without `--expected`, only the game state is checked. To make
an expected file, run the script on QEMU with `--out`. Check every line by
hand, then keep the file.

## Five Targets

On 2026-12-06 the default script gave the expected trace, 45 events with
`hash=0xa4a422dd`, on all five targets
([evidence](../../evidence/input-trace-five-targets-2026-12-06/checks.txt)):

| Target | How the trace ran | Runs |
|---|---|---|
| ESP32-C3 QEMU | `prg32 qemu input-trace` | 3 of 3 |
| ESP32-C6 `pcb1` | `prg32 esp32c6 input-trace --url` ([over HTTP](#over-http)) | 3 of 3 |
| ESP32-P4 `p4devkit1` (bring-up) | `prg32 esp32p4 input-trace --port`, and `--url` | 3 of 3, and the earlier runs |
| PRG32-Qt | `prg32 qemu input-trace --port` against the app's device protocol server, on macOS and on an iPhone | 6 of 6 and 3 of 3 |
| PRG32-iOS | its own Swift port of the tool, playing the script into the player's input calls (Debug builds only), headless, on the Simulator and on an iPhone | each run equal |

PRG32-Qt and PRG32-iOS reached ABI 1.16 (saves and `prg32_read_key`) and the
[input rules](platform_port.md#input-rules) for this. Their work is in pull
requests [riscv-prg32/PRG32-QT#6](https://github.com/riscv-prg32/PRG32-QT/pull/6)
and [riscv-prg32/PRG32-iOS#3](https://github.com/riscv-prg32/PRG32-iOS/pull/3);
how to run the trace there is in each repository's `docs/TESTING.md`.

## Tests Without a Target

[`tests/test_input_trace.py`](../../tests/test_input_trace.py) checks the
following without a target:

- the script checks;
- that the record layout matches `trace.c`;
- the trace text;
- the game model against the expected file.

It also compiles `trace.c` for the computer with a stub `prg32.h`, feeds it
the expected events one frame at a time, and checks that the cartridge's own
code saves exactly the expected trace. It runs it again with a stub save that
refuses the 30 calls (about a second of frames) after each accepted write as
busy, and checks that the save still ends with every event once the frames
come to rest.

## Limits

- The trace drives input through the device protocol (KEY and TYPE) or
  their HTTP routes. That
  makes it the same on every target, but it does not press a GPIO button, a
  USB device or the QEMU keyboard. Those sources reach the same register
  through the [input rules](platform_port.md#input-rules), and the golden
  controller traces cover them.
- **Split frames, fixed.** The trace first ran on the ESP32-P4 with firmware
  where `prg32_input_axis_x()` and `_y()` read the register again for their
  digital fallback. A KEY press that arrived between the reads of one frame
  gave that frame buttons from before the press and an axis from after it.
  Two of four runs showed one such event, `000 none x=0 y=-127` just before
  `LEFT+UP`, because the protocol task runs on the other core
  ([evidence](../../evidence/input-trace-2026-12-06/checks.txt)). Since
  Phase E increment 8 the firmware reads the input
  [once per frame](framework_manual.md#one-snapshot-per-frame). Six runs of
  six on the P4 then gave the expected trace
  ([evidence](../../evidence/input-frame-2026-12-06/checks.txt)).
- The command overwrites `--slot` and deletes the cartridge's save. On a
  board, back up the slot first if it matters.
- PRG32-iOS does not run a device protocol server, so this tool cannot
  drive it: its Swift port plays the same script and compares the same
  expected file. A change to the script, the cartridge or the trace text
  must be copied there too. Neither Qt nor iOS was checked on its other
  platforms (Windows, Linux, Android, TV).
