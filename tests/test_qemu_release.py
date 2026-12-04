"""Tests for prg32/qemu/qemu_release.py: spotting the Espressif QEMU releases
that drop interrupts (docs/usage/qemu.md#qemu-release)."""
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32.qemu import qemu_release  # noqa: E402

ESP_IDF_54 = "QEMU emulator version 9.0.0 (esp_develop_9.0.0_20240606)"
FIRST_FIXED = "QEMU emulator version 9.2.2 (esp_develop_9.2.2_20260417)"
LATEST = "QEMU emulator version 9.2.2 (esp_develop_9.2.2_20261109)"
SOURCE_BUILD = "QEMU emulator version 9.2.2"


class ReleaseDateTest(unittest.TestCase):
    def test_release_builds(self):
        self.assertEqual(qemu_release.release_date(ESP_IDF_54), 20240606)
        self.assertEqual(qemu_release.release_date(LATEST), 20261109)
        self.assertEqual(qemu_release.release_date(
            "QEMU emulator version 9.2.2 (esp-develop-9.2.2-20250228)"), 20250228)

    def test_source_build_has_no_date(self):
        self.assertIsNone(qemu_release.release_date(SOURCE_BUILD))
        self.assertIsNone(qemu_release.release_date(""))


class LosesInterruptsTest(unittest.TestCase):
    def test_releases_before_the_fix(self):
        self.assertTrue(qemu_release.loses_interrupts(ESP_IDF_54))
        self.assertTrue(qemu_release.loses_interrupts(
            "QEMU emulator version 9.2.2 (esp_develop_9.2.2_20250817)"))

    def test_fixed_releases(self):
        self.assertFalse(qemu_release.loses_interrupts(FIRST_FIXED))
        self.assertFalse(qemu_release.loses_interrupts(LATEST))

    def test_unknown_versions_are_not_refused(self):
        self.assertFalse(qemu_release.loses_interrupts(SOURCE_BUILD))
        self.assertFalse(qemu_release.loses_interrupts(""))


class ProblemTest(unittest.TestCase):
    def fake_qemu(self, folder, version):
        path = Path(folder) / "qemu-system-riscv32"
        path.write_text(f"#!/bin/sh\necho '{version}'\necho 'Copyright'\n")
        path.chmod(path.stat().st_mode | stat.S_IXUSR)
        return str(path)

    def test_affected_binary_is_explained(self):
        with tempfile.TemporaryDirectory() as folder:
            message = qemu_release.problem(self.fake_qemu(folder, ESP_IDF_54))
        self.assertIn("esp_develop_9.0.0_20240606", message)
        self.assertIn(qemu_release.FIXED_RELEASE, message)
        self.assertIn("PRG32_QEMU", message)

    def test_fixed_binary_passes(self):
        with tempfile.TemporaryDirectory() as folder:
            self.assertIsNone(qemu_release.problem(self.fake_qemu(folder, LATEST)))

    def test_missing_binary_is_left_to_the_caller(self):
        self.assertIsNone(qemu_release.problem(os.path.join(tempfile.gettempdir(), "no-such-qemu")))


if __name__ == "__main__":
    unittest.main()
