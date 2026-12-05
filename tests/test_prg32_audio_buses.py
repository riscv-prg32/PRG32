"""Music and SFX buses and lost-voice counters on the ABI side (Phase D
increment 6, ABI 1.10).

The four calls, their feature bit audio_buses, the compatible 1.9 hash, the
constants cartridges pass, and the counters in /api/runtime. The engine side
is checked by the golden harness (tests/golden/harness_audio.c,
audio_buses.txt). See docs/software/audio_engine.md#buses-and-lost-voices.
"""
from __future__ import annotations

import json
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32.abi.abi_generated import (  # noqa: E402
    ABI_MINOR, COMPATIBLE_ABI_HASHES, FEATURE_BITS, IMPORT_NAMES)

NEW_CALLS = [
    "prg32_audio_set_bus_volume",
    "prg32_audio_set_channel_bus",
    "prg32_audio_loss_count",
    "prg32_audio_free_voices",
]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


class AbiTest(unittest.TestCase):
    def test_calls_are_appended_behind_the_feature(self) -> None:
        self.assertEqual(IMPORT_NAMES[151:155], NEW_CALLS)
        self.assertEqual(IMPORT_NAMES.index(NEW_CALLS[0]), 151)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        features = {fn["name"]: fn["feature"] for fn in manifest["functions"]}
        for name in NEW_CALLS:
            self.assertEqual(features[name], "audio_buses")

    def test_abi_1_10_keeps_1_9_cartridges_loadable(self) -> None:
        self.assertGreaterEqual(ABI_MINOR, 10)
        self.assertIn(0x37657DE4, COMPATIBLE_ABI_HASHES)

    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_buses"], 1 << 11)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_BUSES\s+\(1u << 11\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_BUSES", provided)

    def test_calls_are_kept_in_the_firmware_image(self) -> None:
        exports = read("components/prg32/prg32_abi_exports.c")
        for name in NEW_CALLS:
            self.assertIn(f"(prg32_any_fn_t){name},", exports)


class ConstantsTest(unittest.TestCase):
    def test_bus_and_loss_numbers(self) -> None:
        """The numbers the ABI notes and the docs give a cartridge."""
        header = read("components/prg32_audio/include/prg32_audio.h")
        expected = {
            "PRG32_AUDIO_BUS_MUSIC": 0,
            "PRG32_AUDIO_BUS_SFX": 1,
            "PRG32_AUDIO_BUS_COUNT": 2,
            "PRG32_AUDIO_LOSS_STOLEN": 0,
            "PRG32_AUDIO_LOSS_OVERRIDDEN": 1,
            "PRG32_AUDIO_LOSS_DROPPED": 2,
            "PRG32_AUDIO_LOSS_LATE": 3,
            "PRG32_AUDIO_LOSS_QUEUE_FULL": 4,
            "PRG32_AUDIO_LOSS_RESERVED": 5,
            "PRG32_AUDIO_LOSS_STALE": 6,     # increment 14
            "PRG32_AUDIO_LOSS_KINDS": 7,
        }
        for name, value in expected.items():
            self.assertRegex(header, rf"#define {name}\s+{value}u\b")


class RuntimeJsonTest(unittest.TestCase):
    def test_runtime_reports_the_counters(self) -> None:
        source = read("components/prg32/prg32_http_games.c")
        for field in ("voices_stolen", "voices_overridden", "notes_dropped"):
            self.assertIn(f'\\"{field}\\":%lu', source)
            self.assertIn(f"audio.{field}", source)


if __name__ == "__main__":
    unittest.main()
