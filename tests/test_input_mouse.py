"""prg32_read_mouse() and the mouse's axes, step by step (Phase E increment 15).

`prg32 esp32p4 input-mouse` asks a person to move, click and turn the wheel
of a USB mouse, and checks what the mouse check cartridge
(tests/input_mouse/mouse.c) saved. These checks compile mouse.c for the host
with a stub prg32.h and run the command's steps against it, with a
simulated person and mouse feeding it frames: every step right, then each
kind of mistake failing its step only, and the skips. The board run is in
evidence/usb-mouse-2026-12-06/. See
docs/hardware/usb_keyboard_mouse.md#checking-the-mouse.
"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from prg32.esp32p4 import input_mouse as im

ROOT = Path(__file__).resolve().parents[1]

STUB_HEADER = r"""
#include <stdint.h>
#include <stddef.h>
#define PRG32_COLOR_BLACK 0x0000
#define PRG32_COLOR_WHITE 0xffff
#define PRG32_COLOR_GREEN 0x07e0
#define PRG32_COLOR_RED 0xf800
#define PRG32_COLOR_CYAN 0x07ff
typedef struct { int16_t dx; int16_t dy; int8_t wheel; uint8_t buttons; } prg32_mouse_t;
int prg32_read_mouse(prg32_mouse_t *mouse);
uint32_t prg32_input_read(void);
int32_t prg32_input_axis_x(void);
int32_t prg32_input_axis_y(void);
uint32_t prg32_ticks_ms(void);
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size);
void prg32_gfx_clear(uint16_t color);
void prg32_gfx_text8(int x, int y, const char *s, uint16_t fg, uint16_t bg);
"""

# Reads frames from stdin, one per line: "dx dy wheel buttons input axis_x
# axis_y" (16 ms apart, like the board's 60 Hz frames); after each, prints
# the last save written as hex.
STUB_DRIVER = r"""
#include <stdio.h>
#include <string.h>
#include "mouse.c"
static prg32_mouse_t g_mouse; static uint32_t g_input, g_ms = 1000; static int32_t g_x, g_y;
static unsigned char g_save[4096]; static uint32_t g_save_size;
int prg32_read_mouse(prg32_mouse_t *m) { *m = g_mouse; return 1; }
uint32_t prg32_input_read(void) { return g_input; }
int32_t prg32_input_axis_x(void) { return g_x; }
int32_t prg32_input_axis_y(void) { return g_y; }
uint32_t prg32_ticks_ms(void) { return g_ms; }
int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size) {
    (void)slot; (void)schema;
    if (size > sizeof(g_save)) return -1;
    memcpy(g_save, data, size); g_save_size = size; return 0;
}
void prg32_gfx_clear(uint16_t c) { (void)c; }
void prg32_gfx_text8(int x, int y, const char *s, uint16_t f, uint16_t b) { (void)x; (void)y; (void)s; (void)f; (void)b; }
static void dump(void) {
    for (uint32_t i = 0; i < g_save_size; ++i) printf("%02x", g_save[i]);
    printf("\n"); fflush(stdout);
}
int main(void) {
    int dx, dy, wheel, x, y; unsigned buttons, input;
    input_mouse_init();
    dump();
    while (scanf("%d %d %d %x %x %d %d", &dx, &dy, &wheel, &buttons, &input, &x, &y) == 7) {
        g_ms += 16;
        g_mouse.dx = (int16_t)dx; g_mouse.dy = (int16_t)dy; g_mouse.wheel = (int8_t)wheel;
        g_mouse.buttons = (uint8_t)buttons; g_input = input; g_x = x; g_y = y;
        input_mouse_update();
        input_mouse_draw();
        dump();
    }
    return 0;
}
"""

BTN = im.BTN


def move(axis: str, direction: int, frames: int = 20, rest_after: int = 2,
         across: int = 0, register: bool = True) -> list[tuple]:
    """A move: `frames` frames of 10 counts, then still; the axes come back
    to 0 `rest_after` frames after the movement stops."""
    pressed = {"x": {1: BTN["RIGHT"], -1: BTN["LEFT"]}, "y": {1: BTN["DOWN"], -1: BTN["UP"]}}
    out = []
    for _ in range(frames):
        dx, dy = (10 * direction, across) if axis == "x" else (across, 10 * direction)
        ax, ay = (127 * direction, 0) if axis == "x" else (0, 127 * direction)
        out.append((dx, dy, 0, 0, pressed[axis][direction] if register else 0, ax, ay))
    last = out[-1]
    out += [(0, 0, 0, 0, last[4], last[5], last[6])] * rest_after
    return out + still(30)


def click(mouse_bit: int, button: str, extra_bit: int = 0, register: bool = True) -> list[tuple]:
    down = (0, 0, 0, mouse_bit | extra_bit, BTN[button] if register else 0, 0, 0)
    return still(2) + [down] * 6 + still(30)


def wheel(counts: list[int]) -> list[tuple]:
    out = []
    for c in counts:
        out += [(0, 0, c, 0, 0, 0, 0)] + still(3)
    return out + still(60)


def still(frames: int) -> list[tuple]:
    return [(0, 0, 0, 0, 0, 0, 0)] * frames


GOOD = [
    move("x", 1), move("x", -1), move("y", 1), move("y", -1),
    click(im.MOUSE_LEFT, "A"), click(im.MOUSE_RIGHT, "B"), click(im.MOUSE_MIDDLE, "SELECT"),
    click(im.MOUSE_BACK, "L"), click(im.MOUSE_FORWARD, "R"),
    wheel([1, 1]), wheel([-1, -2]),
]


@unittest.skipUnless(shutil.which("cc"), "no host C compiler")
class MouseCheckTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = Path(cls.tmp.name)
        (tmp / "prg32.h").write_text(STUB_HEADER, encoding="utf-8")
        shutil.copy(im.SOURCE, tmp / "mouse.c")
        (tmp / "driver.c").write_text(STUB_DRIVER, encoding="utf-8")
        cls.binary = tmp / "driver"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(tmp),
                        str(tmp / "driver.c"), "-o", str(cls.binary)], check=True)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.tmp.cleanup()

    def run_check(self, actions: list[list[tuple]]) -> list[dict]:
        """The command's steps against mouse.c, the person doing actions[i]
        at step i's prompt."""
        process = subprocess.Popen([str(self.binary)], stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, text=True, bufsize=1)
        latest = [process.stdout.readline().strip()]
        todo = list(actions)
        now = [0.0]

        prompts = {step.prompt for step in im.STEPS}

        def say(text: str) -> None:
            if text.split(": ", 1)[1] not in prompts or not todo:
                return
            for frame in todo.pop(0):
                process.stdin.write(" ".join(str(v) if i not in (3, 4) else f"{v:x}"
                                             for i, v in enumerate(frame)) + "\n")
                process.stdin.flush()
                latest[0] = process.stdout.readline().strip()

        def sleep(seconds: float) -> None:
            now[0] += seconds

        mouse = im.Mouse(record=lambda: im.parse_record(bytes.fromhex(latest[0])), say=say,
                         step_seconds=5.0, sleep=sleep, clock=lambda: now[0])
        try:
            return im.run_check(mouse)
        finally:
            process.stdin.close()
            process.wait(timeout=10)
            process.stdout.close()

    def results(self, actions: list[list[tuple]]) -> list[str]:
        return [r["result"] for r in self.run_check(actions)]

    def test_record_layout_matches_mouse_c(self) -> None:
        source = im.SOURCE.read_text(encoding="utf-8")
        self.assertEqual(im.HEADER.size, 64)
        self.assertEqual(im.EVENT.size, 16)
        self.assertIn(f"#define MAX_EVENTS {im.MAX_EVENTS}", source)
        self.assertIn(f"0x{im.MAGIC:08x}u", source)

    def test_every_step_right(self) -> None:
        results = self.run_check(GOOD)
        self.assertEqual([r["result"] for r in results], ["pass"] * len(im.STEPS), results)
        self.assertIn("RIGHT pressed: yes", results[0]["detail"])
        self.assertIn("register showed SELECT: yes", results[6]["detail"])
        self.assertIn("-3 counts in 2 reads (-1 -2)", results[10]["detail"])

    def test_slow_rest_fails_its_step_only(self) -> None:
        actions = list(GOOD)
        actions[1] = move("x", -1, rest_after=12)
        results = self.run_check(actions)
        self.assertEqual(results[1]["result"], "FAIL")
        self.assertIn("axes rested", results[1]["detail"])
        self.assertEqual([r["result"] for r in results[2:]], ["pass"] * (len(im.STEPS) - 2))

    def test_moving_across_fails(self) -> None:
        actions = list(GOOD)
        actions[2] = move("y", 1, across=8)
        self.assertEqual(self.results(actions)[2], "FAIL")

    def test_wrong_register_button_fails(self) -> None:
        actions = list(GOOD)
        actions[5] = click(im.MOUSE_RIGHT, "A")
        results = self.run_check(actions)
        self.assertEqual(results[5]["result"], "FAIL")
        self.assertIn("never showed B", results[5]["detail"])

    def test_another_button_down_fails(self) -> None:
        actions = list(GOOD)
        actions[4] = click(im.MOUSE_LEFT, "A", extra_bit=im.MOUSE_RIGHT)
        self.assertEqual(self.results(actions)[4], "FAIL")

    def test_wheel_the_wrong_way_fails(self) -> None:
        actions = list(GOOD)
        actions[9] = wheel([-1])
        self.assertEqual(self.results(actions)[9], "FAIL")

    def test_left_click_skips_optional_steps(self) -> None:
        actions = list(GOOD)
        for step in (6, 7, 8, 9, 10):
            actions[step] = click(im.MOUSE_LEFT, "A")
        results = self.results(actions)
        self.assertEqual(results[6:], ["skipped"] * 5)
        self.assertEqual(results[:6], ["pass"] * 6)

    def test_nothing_done_times_out(self) -> None:
        actions = list(GOOD)
        actions[0] = still(5)
        self.assertEqual(self.results(actions)[0], "timed out")

    def test_ring_keeps_the_latest_events(self) -> None:
        payload = bytearray(im.HEADER.size + im.MAX_EVENTS * im.EVENT.size)
        im.HEADER.pack_into(payload, 0, im.MAGIC, im.VERSION, 70, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                            0, 0)
        for index in range(70):
            im.EVENT.pack_into(payload, im.HEADER.size + (index % im.MAX_EVENTS) * im.EVENT.size,
                               im.EVENT_WHEEL, 0, 1, 0, 0, 0, 0, 0, index)
        record = im.parse_record(bytes(payload))
        self.assertEqual([e.ms for e in record.events], list(range(6, 70)))
        mouse = im.Mouse(record=lambda: record)
        mouse.read()
        self.assertTrue(mouse.missing(2, record))
        self.assertFalse(mouse.missing(6, record))
        # Events read earlier are kept after the ring overwrites them.
        mouse.seen.update({i: im.Event(i, im.EVENT_WHEEL, 0, 1, 0, 0, 0, i) for i in range(6)})
        self.assertFalse(mouse.missing(0, record))
        self.assertEqual(len(mouse.since(0, record)), 70)
        with self.assertRaises(im.it.TraceError):
            im.parse_record(bytes(payload[:-1]))


class CommandTests(unittest.TestCase):
    def test_registered_for_the_p4(self) -> None:
        cli = (ROOT / "prg32" / "prg32.py").read_text(encoding="utf-8")
        self.assertIn("add_input_mouse_command(esp32p4_sub)", cli)
        self.assertEqual(cli.count("add_input_mouse_command("), 1)

    def test_cartridge_needs_read_mouse(self) -> None:
        module = (ROOT / "prg32" / "esp32p4" / "input_mouse.py").read_text(encoding="utf-8")
        self.assertIn('required_features=["read_mouse"]', module)

    def test_buttons_follow_the_mouse_table(self) -> None:
        """Each click step names the PRG32 button the firmware maps it to."""
        mouse_c = (ROOT / "components" / "prg32" / "prg32_hid_mouse.c").read_text(encoding="utf-8")
        table = mouse_c[mouse_c.index("MOUSE_BUTTONS[PRG32_HID_MOUSE_BUTTONS]"):]
        table = table[:table.index("};")]
        order = re.findall(r"PRG32_BTN_(\w+)", table)
        clicks = [s for s in im.STEPS if isinstance(s, im.Click)]
        self.assertEqual([c.button for c in clicks], order)
        self.assertEqual([c.mouse_bit for c in clicks], [1, 2, 4, 8, 16])


if __name__ == "__main__":
    unittest.main()
