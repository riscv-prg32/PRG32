"""One input snapshot per frame (Phase E increment 8): where the firmware takes it.

The input trace found that a cartridge could read the button register before
a KEY press and an axis after it, within one frame, on the ESP32-P4
(evidence/input-trace-2026-12-06). Now the main loop reads the input once
before the cartridge's calls, and the cartridge's input calls return that
snapshot; the golden controller traces check the behaviour
(tests/golden/harness_controller.c, "[frame]"). These checks keep it wired in:
the main loop begins and ends the frame around the cartridge, the ABI input
calls answer from the snapshot, and the firmware's own waiting loops read live.
See docs/software/framework_manual.md#one-snapshot-per-frame.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "components" / "prg32"


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


class InputFrameTests(unittest.TestCase):
    def test_main_loop_brackets_the_cartridge_calls(self) -> None:
        main = (ROOT / "main" / "main.c").read_text(encoding="utf-8")
        begin = main.index("uint32_t input_snapshot = prg32_input_frame_begin();")
        self.assertNotIn("prg32_controller_read()", main)
        calls = [main.index(call, begin) for call in
                 ("prg32_cart_call_init();", "prg32_cart_call_update();", "prg32_cart_call_draw();")]
        end = main.index("prg32_input_frame_end();", begin)
        self.assertTrue(all(begin < call < end for call in calls))
        # Both branches end the frame: after the cartridge, and with none loaded.
        self.assertEqual(main.count("prg32_input_frame_end();"), 2)

    def test_abi_input_calls_answer_from_the_snapshot(self) -> None:
        source = (COMPONENT / "prg32_input.c").read_text(encoding="utf-8")
        for signature in ("uint32_t prg32_input_read(void)", "int32_t prg32_input_axis_x(void)",
                          "int32_t prg32_input_axis_y(void)"):
            body = function_body(source, signature)
            self.assertIn("if (frame_owned()) {", body, signature)
        # Player and menu reads go through prg32_input_read().
        for signature in ("uint32_t prg32_input_read_player(uint8_t player)",
                          "uint32_t prg32_input_read_menu(void)"):
            self.assertIn("prg32_input_read()", function_body(source, signature), signature)
        # Only the task that began the frame gets the snapshot.
        owned = function_body(source, "static int frame_owned(void)")
        self.assertIn("s_frame.task == xTaskGetCurrentTaskHandle()", owned)
        # Register and axes are captured together.
        capture = function_body(source, "static void frame_capture(void)")
        self.assertIn("prg32_controller_read()", capture)
        self.assertIn("analog_axes(&s_frame.analog_x, &s_frame.analog_y);", capture)

    def test_firmware_loops_read_live(self) -> None:
        # A firmware loop that waits for input (setup menus, text entry,
        # prg32_input_wait_released) would never see a change in a snapshot.
        offenders = []
        for path in sorted(list(COMPONENT.glob("*.c")) + [ROOT / "main" / "main.c"]):
            if path.name in ("prg32_input.c", "prg32_abi_table.c", "prg32_abi_exports.c"):
                continue
            text = path.read_text(encoding="utf-8")
            code = re.sub(r'"(?:[^"\\]|\\.)*"', '""', re.sub(r"/\*.*?\*/", "", text, flags=re.S))
            if re.search(r"\bprg32_input_read(_menu|_player)?\s*\(", code):
                offenders.append(path.name)
        self.assertEqual(offenders, [])
        source = (COMPONENT / "prg32_input.c").read_text(encoding="utf-8")
        self.assertIn("prg32_input_menu_live()", function_body(source, "void prg32_input_wait_released(uint32_t mask)"))

    def test_golden_trace_covers_the_snapshot(self) -> None:
        for profile in ("qemu", "pcb1", "breadboard1", "breadboard2"):
            trace = (ROOT / "tests/golden/expected" / f"input_{profile}_controller.txt").read_text(encoding="utf-8")
            self.assertIn("[frame] one input snapshot per frame", trace)
            self.assertIn("source changed mid-frame, main task: read 002 axis_x 127 axis_y 0", trace)
            self.assertIn("another task reads live: read 005 axis_x -127 axis_y -127", trace)
            self.assertIn("remote A 0 ms, frame 2: begin 010", trace)


if __name__ == "__main__":
    unittest.main()
