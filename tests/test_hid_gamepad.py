"""Check the USB HID game controller mapping on a computer.

tests/hid_gamepad_test.c links the firmware's own prg32_hid_gamepad.c and
prg32_hid_descriptor.c (the report descriptor parser and report decoder that
prg32_usb_hid.c uses on the ESP32-P4) and prg32_input_common.c. It runs with AddressSanitizer when the
compiler has it, so a descriptor read past its end fails the test. Skipped
when no C compiler is available. See docs/hardware/usb_gamepad.md.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "components" / "prg32"
STUBS = ROOT / "tests" / "golden" / "stubs"


class HidGamepadHostTest(unittest.TestCase):
    def build(self, directory: Path, sanitize: bool) -> subprocess.CompletedProcess:
        command = [
            shutil.which("cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
            f"-I{COMPONENT / 'include'}", f"-I{COMPONENT}", f"-I{STUBS}",
            f"-I{ROOT / 'components' / 'prg32_audio' / 'include'}",
            str(ROOT / "tests" / "hid_gamepad_test.c"),
            str(COMPONENT / "prg32_hid_gamepad.c"),
            str(COMPONENT / "prg32_hid_descriptor.c"),
            str(COMPONENT / "prg32_input_common.c"),
            "-o", str(directory / "hid_gamepad"),
        ]
        if sanitize:
            command[2:2] = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        return subprocess.run(command, capture_output=True, text=True)

    def test_mapping_on_host(self) -> None:
        if not shutil.which("cc"):
            self.skipTest("needs a C compiler")
        with tempfile.TemporaryDirectory() as name:
            directory = Path(name)
            result = self.build(directory, sanitize=True)
            if result.returncode != 0:
                result = self.build(directory, sanitize=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(directory / "hid_gamepad")],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class HidGamepadFirmwareTest(unittest.TestCase):
    """The USB host code is ESP32-P4 only and joins the existing input path."""

    def test_kconfig_option_is_p4_only(self) -> None:
        kconfig = (COMPONENT / "Kconfig").read_text(encoding="utf-8")
        entry = re.search(r"config PRG32_USB_HID\n(.*?)\n\n", kconfig, re.S)
        self.assertIsNotNone(entry)
        self.assertIn("depends on IDF_TARGET_ESP32P4", entry.group(1))

    def test_usb_host_hid_component_is_p4_only(self) -> None:
        manifest = (COMPONENT / "idf_component.yml").read_text(encoding="utf-8")
        block = manifest[manifest.index("espressif/usb_host_hid:"):]
        self.assertIn('if: "target == esp32p4"', block)

    def test_other_targets_get_stubs(self) -> None:
        source = (COMPONENT / "prg32_usb_hid.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(CONFIG_PRG32_USB_HID) && CONFIG_PRG32_USB_HID", source)
        self.assertIn("#else /* !CONFIG_PRG32_USB_HID", source)

    def test_controller_and_axes_read_usb(self) -> None:
        controller = (COMPONENT / "prg32_controller.c").read_text(encoding="utf-8")
        self.assertIn("prg32_usb_hid_read()", controller)
        source = (COMPONENT / "prg32_input.c").read_text(encoding="utf-8")
        self.assertIn("prg32_usb_hid_init();", source)
        # Both axes come from the one active analog source, the USB devices
        # among them (Phase E increment 6, tests/test_input_arbitration.py).
        self.assertIn("prg32_usb_hid_get_axes(&xs[ANALOG_USB], &ys[ANALOG_USB])", source)


if __name__ == "__main__":
    unittest.main()
