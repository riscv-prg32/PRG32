"""The ILI9341 driver sends only the rows that changed, and a present with
nothing new does not wait (docs/software/display_presentation.md#frame-time)."""

from __future__ import annotations

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PRG32 = ROOT / "components" / "prg32"
HERE = ROOT / "tests" / "display_flush"
DEFINES = (
    "PRG32_FLASH_RODATA=", "CONFIG_PRG32_DISPLAY_ILI9341=1",
    "PRG32_PIN_LCD_MOSI=1", "PRG32_PIN_LCD_MISO=2", "PRG32_PIN_LCD_SCLK=3",
    "PRG32_PIN_LCD_CS=4", "PRG32_PIN_LCD_DC=5", "PRG32_PIN_LCD_RST=6",
    "PRG32_PIN_LCD_BL=7", "PRG32_PIN_SHARED_RGB_LED=-1",
)


class DisplayFlushTest(unittest.TestCase):
    def run_harness(self, *defines: str) -> dict[str, int]:
        compiler = shutil.which("cc")
        if compiler is None:
            self.skipTest("a host C compiler is required")
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "display_flush"
            build = subprocess.run(
                [compiler, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-function",
                 *[f"-D{define}" for define in (*DEFINES, *defines)],
                 *[f"-I{path}" for path in (
                     HERE / "stubs", ROOT / "tests" / "golden" / "stubs",
                     PRG32 / "include", PRG32,
                     ROOT / "components" / "prg32_audio" / "include")],
                 str(HERE / "harness.c"),
                 *[str(PRG32 / name) for name in (
                     "prg32_display_ili9341.c", "prg32_framebuffer.c",
                     "prg32_gfx_common.c")],
                 "-o", str(binary)],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(lines[-1], "ok")
        return {name: int(value) for name, value in (line.split() for line in lines[:-1])}

    def check_bytes(self, sent: dict[str, int]) -> None:
        whole_area = 320 * 200 * 2
        self.assertLess(sent["clear_and_redraw"], whole_area // 8)
        self.assertLessEqual(sent["every_row_changes"], whole_area)

    def test_synchronous_flush(self) -> None:
        self.check_bytes(self.run_harness())

    def test_asynchronous_flush(self) -> None:
        self.check_bytes(self.run_harness("CONFIG_PRG32_DISPLAY_ASYNC_FLUSH=1"))


if __name__ == "__main__":
    unittest.main()
