"""The HDMI output shows every pixel of the logical frame, scaled, and sends
only the rows that changed (docs/hardware/lt8912b_hdmi.md#frame-time)."""

from __future__ import annotations

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PRG32 = ROOT / "components" / "prg32"


class ScaledRowsTest(unittest.TestCase):
    def run_harness(self, scale: int) -> dict[str, int]:
        compiler = shutil.which("cc")
        if compiler is None:
            self.skipTest("a host C compiler is required")
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "scaled_rows"
            build = subprocess.run(
                [compiler, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-DPRG32_FLASH_RODATA=", f"-DSCALE={scale}",
                 *[f"-I{path}" for path in (
                     ROOT / "tests" / "golden" / "stubs", PRG32 / "include", PRG32,
                     ROOT / "components" / "prg32_audio" / "include")],
                 str(ROOT / "tests" / "scaled_rows" / "harness.c"),
                 *[str(PRG32 / name) for name in (
                     "prg32_scaled_rows.c", "prg32_framebuffer.c", "prg32_gfx_common.c")],
                 "-o", str(binary)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(lines[-1], "ok")
        return {name: int(value) for name, value in (line.split() for line in lines[:-1])}

    def check(self, scale: int) -> None:
        pixels = self.run_harness(scale)
        area = scale * scale
        self.assertEqual(pixels["clear_and_redraw"], 16 * 320 * area)
        self.assertEqual(pixels["small_rect"], 9 * 7 * area)
        self.assertEqual(pixels["every_row"], 200 * 320 * area)

    def test_800x600_doubles_the_image(self) -> None:
        self.check(2)

    def test_1280x720_triples_the_image(self) -> None:
        self.check(3)


if __name__ == "__main__":
    unittest.main()
