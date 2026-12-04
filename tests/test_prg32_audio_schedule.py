"""Scheduled audio calls on the ABI side (Phase D increment 7, ABI 1.11).

The four calls, their feature bit audio_schedule, the compatible 1.10 hash,
the queue size cartridges can rely on, and the new source in every build that
compiles the engine. The timing itself is checked by the golden harness
(tests/golden/harness_audio.c, audio_schedule.txt). See
docs/software/audio_engine.md#scheduled-commands.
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
    "prg32_audio_clock_ms",
    "prg32_audio_note_at",
    "prg32_audio_note_off_at",
    "prg32_audio_play_sample_at",
]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


class AbiTest(unittest.TestCase):
    def test_calls_are_appended_behind_the_feature(self) -> None:
        self.assertEqual(IMPORT_NAMES[155:159], NEW_CALLS)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        features = {fn["name"]: fn["feature"] for fn in manifest["functions"]}
        for name in NEW_CALLS:
            self.assertEqual(features[name], "audio_schedule")

    def test_abi_1_11_keeps_1_10_cartridges_loadable(self) -> None:
        self.assertGreaterEqual(ABI_MINOR, 11)
        self.assertIn(0x0C8E97EA, COMPATIBLE_ABI_HASHES)

    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_schedule"], 1 << 12)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_SCHEDULE\s+\(1u << 12\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_SCHEDULE", provided)

    def test_calls_are_kept_in_the_firmware_image(self) -> None:
        exports = read("components/prg32/prg32_abi_exports.c")
        for name in NEW_CALLS:
            self.assertIn(f"(prg32_any_fn_t){name},", exports)


class SourcesTest(unittest.TestCase):
    def test_queue_size_and_loss_kinds(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio.h")
        self.assertRegex(header, r"#define PRG32_AUDIO_SCHEDULE_SLOTS\s+32u\b")
        self.assertRegex(header, r"#define PRG32_AUDIO_LOSS_LATE\s+3u\b")
        self.assertRegex(header, r"#define PRG32_AUDIO_LOSS_QUEUE_FULL\s+4u\b")

    def test_schedule_source_is_built_with_the_engine(self) -> None:
        self.assertIn('"audio_schedule.c"', read("components/prg32_audio/CMakeLists.txt"))
        self.assertIn('AUDIO / "audio_schedule.c"', read("tests/golden/golden.py"))


class RuntimeJsonTest(unittest.TestCase):
    def test_runtime_reports_the_schedule_counters(self) -> None:
        source = read("components/prg32/prg32_http_games.c")
        for field in ("scheduled_late", "scheduled_refused"):
            self.assertIn(f'\\"{field}\\":%lu', source)
            self.assertIn(f"audio.{field}", source)


if __name__ == "__main__":
    unittest.main()
