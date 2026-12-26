"""The screen reader of tools/multiplayer_wall_test.py matches the firmware.

The tool reads the framebuffer of a running QEMU by symbol name, so renaming or
resizing a firmware variable breaks it without any build error.
"""
import importlib.util
import re
import struct
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FRAMEBUFFER_C = ROOT / "components/prg32/prg32_framebuffer.c"


def load_tool():
    spec = importlib.util.spec_from_file_location("multiplayer_wall_test", ROOT / "tools/multiplayer_wall_test.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module  # dataclasses look their module up
    spec.loader.exec_module(module)
    return module


class WallToolFramebuffer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tool = load_tool()

    def test_firmware_still_has_the_symbols(self):
        source = FRAMEBUFFER_C.read_text(encoding="utf-8")
        self.assertRegex(source, r"static uint8_t g_game_fb\[PRG32_GAME_W \* PRG32_GAME_H\]")
        self.assertRegex(source, r"static uint16_t g_palette\[256\]")
        header = (ROOT / "components/prg32/include/prg32.h").read_text(encoding="utf-8")
        config = (ROOT / "main/prg32_config.h").read_text(encoding="utf-8")
        for name, value in (("PRG32_GAME_W", self.tool.SCREEN_W), ("PRG32_GAME_H", self.tool.GAME_H)):
            match = re.search(rf"#define\s+{name}\s+\(?(\d+)", header + config)
            self.assertIsNotNone(match, name)
            self.assertEqual(int(match[1]), value)

    def test_ball_is_found_in_an_indexed_screen(self):
        tool = self.tool
        palette = bytearray(tool.PALETTE_BYTES)
        struct.pack_into("<H", palette, 7 * 2, 0xF81F & ~0x001F | 0x000F)  # a saturated pink
        indices = bytearray(tool.GAME_BYTES)
        for y in range(60, 100):
            for x in range(100, 141):
                indices[y * tool.SCREEN_W + x] = 7
        screen = tool.expand_framebuffer(bytes(indices), bytes(palette))
        self.assertEqual(len(screen), tool.SCREEN_W * tool.SCREEN_H * 2)
        self.assertEqual(tool.ball_center(screen), 120)
        self.assertIsNone(tool.ball_center(bytes(len(screen))))

    def test_wrong_sizes_are_refused(self):
        with self.assertRaises(ValueError):
            self.tool.expand_framebuffer(b"", b"")

    def samples(self, *claims):
        """Two consoles every 50 ms; each claim is (seconds, leader's ID)."""
        tool = self.tool
        result = []
        start = 0.0
        for seconds, leader in claims:
            for step in range(int(seconds / 0.05)):
                for player in (5, 9):
                    flags = tool.FLAG_READY | 2 << tool.FLAG_ROSTER_SHIFT
                    if player == leader:
                        flags |= tool.FLAG_AUTHORITY
                    result.append(tool.Sample(start + step * 0.05, player, 0, 0, 0, flags, step, "qemu", str(player)))
            start += seconds
        return result, start

    def test_the_checks_wait_for_the_handover(self):
        """A newcomer with the lowest ID leads only after it has settled."""
        formed = self.tool.wall_formed
        before, now = self.samples((2.0, 9))
        self.assertFalse(formed(before, 2, now))
        during, now = self.samples((2.0, 9), (0.2, 5))
        self.assertFalse(formed(during, 2, now))
        after, now = self.samples((2.0, 9), (1.0, 5))
        self.assertTrue(formed(after, 2, now))
        self.assertFalse(formed(after, 3, now))
        self.assertFalse(formed([], 2, now))


if __name__ == "__main__":
    unittest.main()
