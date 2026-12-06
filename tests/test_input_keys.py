"""Typed keys from a USB keyboard, key by key (Phase E increment 13).

`prg32 esp32p4 input-keys` asks a person for Escape, Delete, Caps Lock,
symbols and the keypad, and compares what prg32_read_key() gave the input
trace cartridge. These checks run its steps against a simulated person, and
check that every expected character is one the firmware's table types for
the key the prompt names (prg32_hid_keyboard_ascii, compiled for the host by
tests/hid_keyboard_mouse_test.c). The board run is in
evidence/usb-keys-2026-12-06/. See
docs/hardware/usb_keyboard_mouse.md#checking-the-keys.
"""

import unittest
from pathlib import Path

from prg32.esp32p4 import input_keys as ik

ROOT = Path(__file__).resolve().parents[1]
KEYBOARD = (ROOT / "components" / "prg32" / "prg32_hid_keyboard.c").read_text(encoding="utf-8")


class Person:
    """Types, for each prompt, the keys a script says."""

    def __init__(self, answers: list[str | list[int]]) -> None:
        self.answers = list(answers)
        self.typed: list[int] = []
        self.now = 0.0

    def say(self, text: str) -> None:
        if text.split(": ", 1)[1].startswith("read"):
            return
        answer = self.answers.pop(0)
        self.typed += [ord(c) for c in answer] if isinstance(answer, str) else answer

    def board(self) -> ik.Keyboard:
        def sleep(seconds: float) -> None:
            self.now += seconds

        return ik.Keyboard(keys=lambda: list(self.typed), say=self.say, step_seconds=5.0,
                           sleep=sleep, clock=lambda: self.now)


RIGHT = [list(step.expected) for step in ik.STEPS]


class StepTests(unittest.TestCase):
    def test_all_right(self) -> None:
        results = ik.run_check(Person(RIGHT).board())
        self.assertEqual([r["result"] for r in results], ["pass"] * len(ik.STEPS))

    def test_a_wrong_key_fails_that_step_only(self) -> None:
        answers = list(RIGHT)
        answers[2] = "q1"  # Caps Lock not applied
        results = ik.run_check(Person(answers).board())
        self.assertEqual([r["step"] for r in results if r["result"] != "pass"], [3])
        self.assertEqual(results[2]["read"], "'q' '1'")

    def test_an_extra_key_fails(self) -> None:
        answers = list(RIGHT)
        answers[0] = [27, 27]
        self.assertEqual(ik.run_check(Person(answers).board())[0]["result"], "FAIL")

    def test_nothing_typed_times_out(self) -> None:
        answers = list(RIGHT)
        answers[1] = []
        self.assertEqual(ik.run_check(Person(answers).board())[1]["result"], "timed out")

    def test_the_keypad_can_be_skipped(self) -> None:
        answers = list(RIGHT)
        answers[-1] = " "
        self.assertEqual(ik.run_check(Person(answers).board())[-1]["result"], "skipped")
        self.assertFalse(any(s.optional for s in ik.STEPS[:-1]))


class TableTests(unittest.TestCase):
    def test_expected_characters_are_in_the_firmware_table(self) -> None:
        # Escape and Delete, the US symbols with Shift, and the keypad as the
        # steps expect them.
        self.assertIn("{'\\n', '\\n'}, {27, 27}, {8, 8}, {'\\t', '\\t'}, {' ', ' '},", KEYBOARD)
        self.assertIn("return 127;   /* Delete (forward) */", KEYBOARD)
        for pair in ("{'`', '~'}", "{'\\\\', '|'}", "{';', ':'}", "{'\\'', '\"'}", "{',', '<'}",
                     "{'.', '>'}", "{'/', '?'}"):
            self.assertIn(pair, KEYBOARD, pair)
        self.assertIn('KEYPAD_KEYS[] = "/*-+\\n1234567890.";', KEYBOARD)
        # Caps Lock changes letters only, and Shift undoes it.
        self.assertIn("letter ? (shift ^ text->caps_lock) : shift", KEYBOARD)

    def test_registered_for_the_p4(self) -> None:
        cli = (ROOT / "prg32" / "prg32.py").read_text(encoding="utf-8")
        self.assertIn("add_input_keys_command(esp32p4_sub)", cli)


if __name__ == "__main__":
    unittest.main()
