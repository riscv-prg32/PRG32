"""Input arbitration (Phase E increment 6): where the firmware applies its rules.

The rules themselves, prg32_input_cancel_opposing() and
prg32_input_analog_select(), are tested in C by tests/hid_keyboard_mouse_test.c,
and their effect on what a cartridge reads by the golden controller traces
(tests/golden/harness_controller.c). These checks keep them wired in: opposing
directions cancel once, on the joined register, after the restart hotkey; and
one analog source drives both axes, among the GPIO stick and USB and among the
USB devices. See docs/software/framework_manual.md#input.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "components" / "prg32"


def read(name: str) -> str:
    return (COMPONENT / name).read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


class InputArbitrationTests(unittest.TestCase):
    def test_opposing_directions_cancel_on_the_joined_register(self) -> None:
        body = function_body(read("prg32_controller.c"), "uint32_t prg32_controller_read(void)")
        # Every source is joined before the rule, and the rule is the result.
        last_source = max(body.index(call) for call in (
            "read_gpio_buttons()", "prg32_usb_hid_read()", "prg32_qemu_input_read()",
            "prg32_diag_input_state()", "read_remote_keys()"))
        self.assertLess(last_source, body.index("prg32_input_cancel_opposing(v)"))
        self.assertIn("return prg32_input_cancel_opposing(v);", body)
        # The restart hotkey still sees DOWN when UP is held too.
        self.assertLess(body.index("restart_hotkey_held(v)"), body.index("prg32_input_cancel_opposing(v)"))
        self.assertEqual(body.count("prg32_input_cancel_opposing("), 1)

    def test_restart_hotkey_needs_a_two_second_hold(self) -> None:
        source = read("prg32_controller.c")
        self.assertIn("#define PRG32_RESTART_HOTKEY_HOLD_MS 2000u", source)
        self.assertEqual(source.count("esp_restart();"), 1)
        self.assertIn("test_long_press();",
                      (ROOT / "tests" / "hid_keyboard_mouse_test.c").read_text(encoding="utf-8"))
        for profile in ("qemu", "pcb1", "breadboard1", "breadboard2"):
            trace = (ROOT / "tests/golden/expected" / f"input_{profile}_controller.txt").read_text(encoding="utf-8")
            self.assertRegex(trace, r"B let go at 1998 ms -> \w+ active=000 restarts=0")
            self.assertRegex(trace, r"t=4498 held again, UP too -> \w+ active=000 restarts=1")
            # Nothing else in the trace, such as every pin low, restarts.
            self.assertNotIn("restarts=2", trace)

    def test_one_analog_source_drives_both_axes(self) -> None:
        source = read("prg32_input.c")
        self.assertIn("enum { ANALOG_GPIO, ANALOG_USB, ANALOG_SOURCES };", source)
        body = function_body(source, "static void analog_axes(int *x, int *y)")
        self.assertIn("prg32_input_analog_select(&s_analog, xs, ys, ANALOG_SOURCES)", body)
        for axis in ("prg32_input_axis_x(void)", "prg32_input_axis_y(void)"):
            axis_body = function_body(source, "int32_t " + axis)
            self.assertIn("analog_axes(&x, &y);", axis_body)
            self.assertNotIn("prg32_usb_hid_get_axes", axis_body)
            self.assertNotIn("prg32_joystick_analog_get_axes", axis_body)

    def test_usb_devices_choose_one_source(self) -> None:
        source = read("prg32_usb_hid.c")
        body = function_body(source, "int prg32_usb_hid_get_axes(int *out_x, int *out_y) {\n    int x = 0;")
        self.assertIn("prg32_input_analog_select(&g_axes_arbiter, xs, ys,", body)
        self.assertNotIn("if (x == 0)", body)
        # The choice is made under the lock that guards the slots.
        select = body.index("int source = prg32_input_analog_select(")
        self.assertLess(body.index("prg32_port_lock(&g_lock);"), select)
        self.assertLess(select, body.index("prg32_port_unlock(&g_lock);"))

    def test_rules_live_in_the_shared_input_code(self) -> None:
        header = read("prg32_input_common.h")
        for declaration in ("uint32_t prg32_input_cancel_opposing(uint32_t buttons);",
                            "int prg32_input_analog_select(prg32_input_analog_arbiter_t *arbiter,"):
            self.assertIn(declaration, header)
        test = (ROOT / "tests" / "hid_keyboard_mouse_test.c").read_text(encoding="utf-8")
        self.assertIn("test_cancel_opposing();", test)
        self.assertIn("test_analog_select();", test)

    def test_golden_trace_covers_cancelling_across_sources(self) -> None:
        for profile in ("qemu", "pcb1", "breadboard1", "breadboard2"):
            trace = (ROOT / "tests/golden/expected" / f"input_{profile}_controller.txt").read_text(encoding="utf-8")
            self.assertIn("[sources] opposing directions cancel", trace)
            self.assertRegex(trace, r"diag LEFT, qemu RIGHT -> 000 ")
            # No line of the trace reads LEFT with RIGHT, or UP with DOWN.
            values = re.findall(r"(?:-> |player[01] |menu )([0-9a-f]{3})\b", trace)
            self.assertTrue(values)
            for value in values:
                bits = int(value, 16)
                self.assertNotEqual(bits & 0x3, 0x3, value)
                self.assertNotEqual(bits & 0xC, 0xC, value)


if __name__ == "__main__":
    unittest.main()
