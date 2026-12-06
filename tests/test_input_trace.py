"""Input trace (Phase E): the script, the record, the game model, and the cartridge.

`prg32 <target> input-trace` (prg32/input_trace.py) plays a script on a
running target and compares what tests/input_trace/trace.c read with
tests/input_trace/default.expected.txt. These checks run without a target:
the script and record formats, the Python model of the game against the
expected trace, and trace.c itself, compiled for the host with a stub
prg32.h and fed the expected events. See docs/software/input_trace.md.
"""

import re
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from prg32 import input_trace as it

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "tests" / "input_trace" / "trace.c"

STUB_HEADER = r"""
#include <stdint.h>
#include <stddef.h>
#define PRG32_BTN_LEFT (1u << 0)
#define PRG32_BTN_RIGHT (1u << 1)
#define PRG32_BTN_UP (1u << 2)
#define PRG32_BTN_DOWN (1u << 3)
#define PRG32_BTN_A (1u << 4)
#define PRG32_BTN_B (1u << 5)
#define PRG32_BTN_START (1u << 6)
#define PRG32_KEY_NONE 0u
#define PRG32_KEY_BACKSPACE 8u
#define PRG32_KEY_ENTER 10u
#define PRG32_COLOR_BLACK 0x0000
#define PRG32_COLOR_WHITE 0xffff
#define PRG32_COLOR_GREEN 0x07e0
#define PRG32_COLOR_BLUE 0x001f
#define PRG32_COLOR_YELLOW 0xffe0
#define PRG32_COLOR_CYAN 0x07ff
uint32_t prg32_input_read(void);
int32_t prg32_input_axis_x(void);
int32_t prg32_input_axis_y(void);
uint16_t prg32_read_key(void);
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size);
void prg32_gfx_clear(uint16_t color);
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t color);
void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg);
"""

# Plays frames read from stdin, one per line: "buttons axis_x axis_y key"
# (key 0 for none), then prints the last save as hex. With an argument N the
# fake save refuses the N calls after each accepted write as busy, as the
# firmware does within a second of a slot's last write (Phase F increment 12;
# a second is about 30 frames).
STUB_DRIVER = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "trace.c"
static uint32_t g_buttons; static int32_t g_x, g_y; static uint16_t g_key;
static unsigned char g_save[4096]; static uint32_t g_save_size;
static int g_busy_calls, g_busy_left, g_refused;
uint32_t prg32_input_read(void) { return g_buttons; }
int32_t prg32_input_axis_x(void) { return g_x; }
int32_t prg32_input_axis_y(void) { return g_y; }
uint16_t prg32_read_key(void) { uint16_t k = g_key; g_key = 0; return k; }
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size) {
    (void)slot; (void)schema;
    if (size > sizeof(g_save)) return -1;
    if (g_busy_left > 0) { g_busy_left--; g_refused++; return -8; } /* PRG32_SAVE_ERR_BUSY */
    memcpy(g_save, data, size); g_save_size = size; g_busy_left = g_busy_calls; return 0;
}
void prg32_gfx_clear(uint16_t c) { (void)c; }
void prg32_gfx_rect(int x, int y, int w, int h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
void prg32_gfx_text8(int x, int y, const char *s, uint16_t f, uint16_t b) { (void)x; (void)y; (void)s; (void)f; (void)b; }
int main(int argc, char **argv) {
    unsigned b, k; int x, y;
    g_busy_calls = argc > 1 ? atoi(argv[1]) : 0;
    input_trace_init();
    while (scanf("%x %d %d %u", &b, &x, &y, &k) == 4) {
        g_buttons = b; g_x = x; g_y = y; g_key = (uint16_t)k;
        input_trace_update();
        input_trace_draw();
    }
    for (uint32_t i = 0; i < g_save_size; ++i) printf("%02x", g_save[i]);
    printf("\n");
    fprintf(stderr, "refused %d\n", g_refused);
    return 0;
}
"""

KEY_BY_NAME = {name: code for code, name in it.KEY_NAMES.items()}


def expected_lines() -> list[str]:
    return [line for line in it.DEFAULT_EXPECTED.read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.startswith("#")]


def events_from_trace(lines: list[str]) -> list[it.Event]:
    """The events a trace's text describes."""
    events = []
    for line in lines:
        match = re.match(r"\s*\d+ input ([0-9a-f]{3}) \S+ x=(-?\d+) y=(-?\d+)$", line)
        if match:
            events.append(it.Event(it.EVENT_INPUT, 0, int(match[1], 16), int(match[2]), int(match[3])))
            continue
        match = re.match(r"\s*\d+ key (.+)$", line)
        if match:
            name = match[1]
            code = KEY_BY_NAME[name] if name in KEY_BY_NAME else ord(eval(name))  # noqa: S307 (a repr'd char)
            events.append(it.Event(it.EVENT_KEY, code))
    return events


def pack_record(events: list[it.Event], state: it.GameState, seen: int | None = None) -> bytes:
    text = state.text.encode("ascii")
    header = it.HEADER.pack(it.MAGIC, it.VERSION, len(events) if seen is None else seen, state.hash,
                            state.cursor_x, state.cursor_y, state.score, state.moves, state.blocked,
                            state.submits, len(text), text.ljust(64, b"\0"))
    body = b"".join(e.pack() for e in events[:it.MAX_EVENTS])
    return header + body.ljust(it.MAX_EVENTS * it.EVENT.size, b"\0")


class ScriptTests(unittest.TestCase):
    def test_default_script_loads(self) -> None:
        script = it.read_script(it.DEFAULT_SCRIPT)
        self.assertEqual(script.gap_ms, 250)
        kinds = {next(iter(step)) for step in script.steps}
        self.assertEqual(kinds, {"key", "type", "wait_ms"})
        self.assertIn({"key": ["LEFT", "RIGHT"], "hold_ms": 150}, script.steps)

    def test_key_names_are_upper_cased_and_checked(self) -> None:
        script = it.load_script({"steps": [{"key": ["right", "A"]}]})
        self.assertEqual(script.steps, [{"key": ["RIGHT", "A"], "hold_ms": 150}])
        with self.assertRaisesRegex(it.TraceError, "unknown key 'JUMP'"):
            it.load_script({"steps": [{"key": ["JUMP"]}]})
        # The device's own key list narrows the names.
        with self.assertRaisesRegex(it.TraceError, "unknown key 'L'"):
            it.load_script({"steps": [{"key": ["L"]}]}, ("LEFT", "RIGHT"))

    def test_malformed_scripts_are_refused(self) -> None:
        for data, message in (
            ([], "non-empty \"steps\""),
            ({"steps": []}, "non-empty \"steps\""),
            ({"steps": [{}]}, "exactly one of"),
            ({"steps": [{"key": ["A"], "type": "x"}]}, "exactly one of"),
            ({"steps": [{"key": "A"}]}, "list of key names"),
            ({"steps": [{"key": ["A"], "hold_ms": 0}]}, "hold_ms"),
            ({"steps": [{"type": ""}]}, "non-empty string"),
            ({"steps": [{"wait_ms": -1}]}, "wait_ms"),
            ({"gap_ms": "1", "steps": [{"wait_ms": 1}]}, "gap_ms"),
        ):
            with self.subTest(data=data), self.assertRaisesRegex(it.TraceError, message):
                it.load_script(data)


class RecordTests(unittest.TestCase):
    def test_layout_matches_trace_c(self) -> None:
        source = SOURCE.read_text(encoding="utf-8")
        self.assertIn(f"#define MAX_EVENTS {it.MAX_EVENTS}\n", source)
        self.assertIn(f"#define TEXT_MAX {it.TEXT_MAX}\n", source)
        self.assertIn(f"#define TRACE_MAGIC 0x{it.MAGIC:08x}u", source)
        self.assertIn(f"#define TRACE_VERSION {it.VERSION}u", source)
        record = source[source.index("typedef struct {\n    uint32_t magic;"):]
        record = record[:record.index("} trace_record_t;")]
        fields = re.findall(r"^\s+\w+ (\w+)(?:\[[^\]]+\])?;", record, re.M)
        self.assertEqual(fields, ["magic", "version", "events", "hash", "cursor_x", "cursor_y", "score",
                                  "moves", "blocked", "submits", "text_length", "text", "event"])
        self.assertEqual(it.HEADER.size, 11 * 4 + 64)
        self.assertEqual(it.EVENT.size, 8)

    def test_round_trip_and_replay(self) -> None:
        events = [it.Event(it.EVENT_INPUT, 0, 0x002, 127, 0), it.Event(it.EVENT_INPUT),
                  it.Event(it.EVENT_KEY, ord("x")), it.Event(it.EVENT_KEY, 10)]
        state = it.replay(events)
        self.assertEqual((state.cursor_x, state.score, state.submits, state.text), (9, 1, 1, ""))
        record = it.parse_record(pack_record(events, state))
        self.assertEqual(record.events, events)
        self.assertEqual(it.check_state(record), [])
        lines = it.format_trace(record)
        self.assertEqual(lines[1], "  1 input 002 RIGHT x=127 y=0")
        self.assertEqual(lines[3], "  3 key 'x'")
        self.assertEqual(lines[4], "  4 key Enter")

    def test_a_state_the_events_do_not_give_is_reported(self) -> None:
        events = [it.Event(it.EVENT_INPUT, 0, 0x010)]
        state = it.replay(events)
        state.score += 1
        problems = it.check_state(it.parse_record(pack_record(events, state)))
        self.assertEqual(problems, ["score: the cartridge has 2, the replayed events give 1"])

    def test_more_events_than_kept(self) -> None:
        events = [it.Event(it.EVENT_INPUT, 0, i % 2) for i in range(it.MAX_EVENTS)]
        record = it.parse_record(pack_record(events, it.replay(events), seen=it.MAX_EVENTS + 3))
        self.assertIn("... 3 more events not kept", it.format_trace(record))
        self.assertTrue(it.check_state(record))

    def test_bad_saves_are_refused(self) -> None:
        good = pack_record([], it.GameState())
        with self.assertRaisesRegex(it.TraceError, "holds 10 bytes"):
            it.parse_record(good[:10])
        with self.assertRaisesRegex(it.TraceError, "not an input trace"):
            it.parse_record(b"\0\0\0\0" + good[4:])
        with self.assertRaisesRegex(it.TraceError, "version 2"):
            it.parse_record(good[:4] + struct.pack("<I", 2) + good[8:])

    def test_compare_ignores_comments_and_shows_a_diff(self) -> None:
        self.assertEqual(it.compare(["a", "b"], ["# note", "a", "", "b"]), [])
        diff = it.compare(["a", "c"], ["a", "b"])
        self.assertIn("-b", diff)
        self.assertIn("+c", diff)


class ExpectedTraceTests(unittest.TestCase):
    def test_expected_state_follows_from_its_events(self) -> None:
        lines = expected_lines()
        events = events_from_trace(lines)
        self.assertEqual(lines[0], f"events {len(events)}")
        state = it.replay(events)
        record = it.Record(len(events), events, state)
        self.assertEqual(it.format_trace(record), lines)

    def test_expected_trace_has_no_opposing_directions(self) -> None:
        for event in events_from_trace(expected_lines()):
            self.assertNotEqual(event.buttons & 0x3, 0x3)
            self.assertNotEqual(event.buttons & 0xC, 0xC)

    @unittest.skipUnless(shutil.which("cc"), "no host C compiler")
    @staticmethod
    def expected_frames() -> list[str]:
        """One frame per expected event, each followed by a frame where
        nothing changes (it must add no event). The first frame is at rest."""
        frames = ["0 0 0 0"]
        buttons, axis_x, axis_y = 0, 0, 0
        for event in events_from_trace(expected_lines()):
            key = 0
            if event.kind == it.EVENT_INPUT:
                buttons, axis_x, axis_y = event.buttons, event.axis_x, event.axis_y
            else:
                key = event.key
            frames.append(f"{buttons:x} {axis_x} {axis_y} {key}")
            frames.append(f"{buttons:x} {axis_x} {axis_y} 0")
        return frames

    @staticmethod
    def run_trace_c(frames: list[str], busy_calls: int = 0) -> tuple[it.Record, int]:
        """trace.c on the host: the last save and how many writes were refused."""
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "prg32.h").write_text(STUB_HEADER, encoding="utf-8")
            shutil.copy(SOURCE, tmp_path / "trace.c")
            (tmp_path / "driver.c").write_text(STUB_DRIVER, encoding="utf-8")
            binary = tmp_path / "driver"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", tmp,
                            str(tmp_path / "driver.c"), "-o", str(binary)], check=True)
            run = subprocess.run([str(binary), str(busy_calls)], input="\n".join(frames) + "\n",
                                 capture_output=True, text=True, check=True)
        refused = int(re.search(r"refused (\d+)", run.stderr)[1])
        return it.parse_record(bytes.fromhex(run.stdout.strip())), refused

    def test_trace_c_computes_the_expected_trace(self) -> None:
        """trace.c on the host, fed the expected events one per frame, saves
        exactly the expected trace and game state."""
        record, refused = self.run_trace_c(self.expected_frames())
        self.assertEqual(refused, 0)
        self.assertEqual(it.format_trace(record), expected_lines())
        self.assertEqual(it.check_state(record), [])

    def test_trace_c_retries_a_save_refused_as_busy(self) -> None:
        """The firmware refuses a changed write within a second of the last
        one (PRG32_SAVE_ERR_BUSY). trace.c tries again on later frames, so
        once the events stop the save still holds all of them; before the
        fix it stopped at the event of the last accepted write."""
        busy = 30   # about a second of frames
        frames = self.expected_frames()
        # The events arrive far faster than one a second: most writes are
        # refused. Then a second of frames at rest, as the host waits.
        record, refused = self.run_trace_c(frames + [frames[-1]] * (busy + 1), busy)
        self.assertGreater(refused, len(frames) // 2)
        self.assertEqual(it.format_trace(record), expected_lines())
        self.assertEqual(it.check_state(record), [])
        # Without the frames at rest the save lags behind the events.
        lagging, _ = self.run_trace_c(frames, busy)
        self.assertLess(lagging.events_seen, record.events_seen)


    def test_the_host_waits_longer_than_the_save_interval(self) -> None:
        header = (ROOT / "components/prg32/include/prg32.h").read_text(encoding="utf-8")
        ms = int(re.search(r"#define PRG32_SAVE_MIN_INTERVAL_MS (\d+)u", header)[1])
        self.assertEqual(it.SAVE_MIN_INTERVAL_S, ms / 1000.0)
        reads = []

        def read(device):
            reads.append(time_now[0])
            return it.parse_record(pack_record([], it.replay([])))
        time_now = [0.0]

        def sleep(seconds):
            time_now[0] += seconds
        with mock.patch.object(it, "_read_record", read), mock.patch.object(it.time, "sleep", sleep):
            it._settled_record(object())
        self.assertGreater(reads[1] - reads[0], it.SAVE_MIN_INTERVAL_S)


class CommandTests(unittest.TestCase):
    def test_registered_on_every_target(self) -> None:
        cli = (ROOT / "prg32" / "prg32.py").read_text(encoding="utf-8")
        self.assertEqual(cli.count("add_input_trace_command("), 3)
        for target in ("esp32c6_sub", "esp32p4_sub", "qemu_sub"):
            self.assertIn(f"add_input_trace_command({target},", cli)

    def test_cartridge_needs_read_key(self) -> None:
        module = (ROOT / "prg32" / "input_trace.py").read_text(encoding="utf-8")
        self.assertIn('required_features=["read_key"]', module)


if __name__ == "__main__":
    unittest.main()
