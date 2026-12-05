#!/usr/bin/env python3
"""Checks of the MOD Demo's module, read back from the bytes make_song.py
builds: the header the firmware's parser accepts (an 8-channel "8CHN" module,
docs/software/audio_engine.md#mod-playback), every period a ProTracker note,
every sample number a sample that exists, the effects the screen names
present in their patterns, and the order-to-pattern rule moddemo.c uses."""
from __future__ import annotations

import struct
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "scripts"))

import make_song  # noqa: E402

MODULE = make_song.build()
CHANNELS = 8
PATTERN_SIZE = 64 * CHANNELS * 4


def cells(pattern: int):
    base = 1084 + pattern * PATTERN_SIZE
    for row in range(64):
        for ch in range(CHANNELS):
            c = MODULE[base + (row * CHANNELS + ch) * 4: base + (row * CHANNELS + ch) * 4 + 4]
            sample = (c[0] & 0xF0) | (c[2] >> 4)
            period = ((c[0] & 0x0F) << 8) | c[1]
            yield row, ch, sample, period, c[2] & 0x0F, c[3]


def effects(pattern: int) -> set[str]:
    """The effects of a pattern as '8xx', 'E4x' style names with their value."""
    found = set()
    for _, _, _, _, effect, param in cells(pattern):
        if effect == 0xE:
            found.add(f"E{param >> 4:X}{param & 15:X}")
        elif effect or param:
            found.add(f"{effect:X}xx")
    return found


class HeaderTest(unittest.TestCase):
    def test_tag_orders_and_size(self) -> None:
        self.assertEqual(MODULE[1080:1084], b"8CHN")
        song_length, restart = MODULE[950], MODULE[951]
        orders = list(MODULE[952:952 + 128])
        self.assertEqual(song_length, len(make_song.ORDERS))
        self.assertLess(restart, song_length)
        self.assertEqual(orders[:song_length], make_song.ORDERS)
        self.assertTrue(all(o == 0 for o in orders[song_length:]))
        patterns = max(orders) + 1
        samples = sum(struct.unpack_from(">H", MODULE, 20 + s * 30 + 22)[0] * 2
                      for s in range(31))
        self.assertEqual(len(MODULE), 1084 + patterns * PATTERN_SIZE + samples)
        # Well inside a 128 KiB cartridge slot with the code.
        self.assertLess(len(MODULE), 32 * 1024)

    def test_samples(self) -> None:
        for s in range(31):
            h = 20 + s * 30
            length, = struct.unpack_from(">H", MODULE, h + 22)
            volume = MODULE[h + 25]
            loop_start, loop_length = struct.unpack_from(">HH", MODULE, h + 26)
            self.assertLessEqual(volume, 64)
            if length:
                self.assertLessEqual(loop_start + (loop_length if loop_length > 1 else 0),
                                     length)


class PatternTest(unittest.TestCase):
    def test_periods_and_samples(self) -> None:
        present = {s + 1 for s in range(31)
                   if struct.unpack_from(">H", MODULE, 20 + s * 30 + 22)[0]}
        for pattern in range(4):
            for row, ch, sample, period, _, _ in cells(pattern):
                where = f"pattern {pattern} row {row} channel {ch}"
                if period:
                    self.assertIn(period, make_song.PERIODS, where)
                if sample:
                    self.assertIn(sample, present, where)

    def test_the_effects_the_screen_names(self) -> None:
        """moddemo.c's draw_part() lines, pattern by pattern."""
        self.assertTrue({"E00", "E72", "0xx"} <= effects(0))
        self.assertTrue(any(e.startswith("E8") for e in effects(0)))
        main = effects(1)
        self.assertTrue({"E01", "8xx", "E41", "E5D"} <= main)
        self.assertTrue({"E31", "3xx", "E42"} <= effects(2))
        brk = effects(3)
        self.assertTrue({"EC2", "E93", "E92", "EE1"} <= brk)

    def test_hats_sweep_left_to_right(self) -> None:
        pans = [param for _, ch, _, _, effect, param in cells(1)
                if ch == make_song.CH_DRUM and effect == 0x8]
        self.assertEqual(pans, sorted(pans))
        self.assertLess(pans[0], 0x10)
        self.assertGreater(pans[-1], 0xF0)

    def test_order_to_pattern_rule(self) -> None:
        """moddemo.c names the part from the order alone."""
        for order, pattern in enumerate(make_song.ORDERS):
            expected = 0 if order == 0 else 1 + (order - 1) % 3
            self.assertEqual(pattern, expected, f"order {order}")
        self.assertEqual(make_song.RESTART, 1)


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
