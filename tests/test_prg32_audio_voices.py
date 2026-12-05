"""Voices and reserves on the ABI and build side (Phase D increment 8, ABI 1.12).

The three calls, their feature bit audio_voices, the compatible 1.11 hash, the
loss kind a cartridge reads, the voice counts each target is built with, the
tracker kept to its first 8 channels, the 32-voice golden build, and the
counters in /api/runtime. The allocation rules themselves are checked by the
golden harness (tests/golden/harness_audio.c, audio_reserve.txt and
audio_voices32.txt). See docs/software/audio_engine.md#voices-and-reserves.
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
    "prg32_audio_voice_count",
    "prg32_audio_reserve_voices",
    "prg32_audio_bus_voices",
]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


class AbiTest(unittest.TestCase):
    def test_calls_are_appended_behind_the_feature(self) -> None:
        self.assertEqual(IMPORT_NAMES[159:162], NEW_CALLS)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        features = {fn["name"]: fn["feature"] for fn in manifest["functions"]}
        for name in NEW_CALLS:
            self.assertEqual(features[name], "audio_voices")

    def test_abi_1_12_keeps_1_11_cartridges_loadable(self) -> None:
        self.assertGreaterEqual(ABI_MINOR, 12)
        self.assertIn(0xA54883E7, COMPATIBLE_ABI_HASHES)

    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_voices"], 1 << 13)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_VOICES\s+\(1u << 13\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_VOICES", provided)

    def test_calls_are_kept_in_the_firmware_image(self) -> None:
        exports = read("components/prg32/prg32_abi_exports.c")
        for name in NEW_CALLS:
            self.assertIn(f"(prg32_any_fn_t){name},", exports)

    def test_reserved_loss_kind(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio.h")
        self.assertRegex(header, r"#define PRG32_AUDIO_LOSS_RESERVED\s+5u\b")
        # Later kinds are appended (increment 14: STALE), never renumbered.
        kinds = int(re.search(r"#define PRG32_AUDIO_LOSS_KINDS\s+(\d+)u\b", header).group(1))
        self.assertGreater(kinds, 5)


class VoiceCountTest(unittest.TestCase):
    def test_kconfig_allows_32_voices(self) -> None:
        kconfig = read("components/prg32_audio/Kconfig")
        block = kconfig[kconfig.index("config PRG32_AUDIO_MAX_VOICES"):]
        self.assertRegex(block.split("config ", 2)[1], r"range 1 32\b")

    def test_targets_voice_counts(self) -> None:
        """8 on the ESP32-C6 and QEMU, 32 on the ESP32-P4."""
        def voices(profile: str) -> str | None:
            match = re.search(r"^CONFIG_PRG32_AUDIO_MAX_VOICES=(\d+)$", read(profile), re.M)
            return match.group(1) if match else None
        self.assertEqual(voices("profiles/sdkconfig.defaults"), "8")
        self.assertEqual(voices("profiles/sdkconfig.defaults.qemu"), "8")
        self.assertEqual(voices("profiles/sdkconfig.defaults.esp32p4"), "32")
        self.assertIsNone(voices("profiles/sdkconfig.defaults.esp32c6"))

    def test_tracker_keeps_to_eight_channels(self) -> None:
        internal = read("components/prg32_audio/audio_internal.h")
        self.assertRegex(internal, r"#define PRG32_AUDIO_TRACKER_CHANNELS 8\b")
        tracker = read("components/prg32_audio/audio_tracker.c")
        self.assertIn("event->arg0 % PRG32_AUDIO_TRACKER_CHANNELS", tracker)
        self.assertNotIn("% CONFIG_PRG32_AUDIO_MAX_VOICES", tracker)
        self.assertEqual(tracker.count("event->arg0 < PRG32_AUDIO_TRACKER_CHANNELS"), 3)

    def test_golden_vectors_build_the_32_voice_engine(self) -> None:
        golden = read("tests/golden/golden.py")
        self.assertIn('"CONFIG_PRG32_AUDIO_MAX_VOICES=32"', golden)
        self.assertIn("differs between the 8- and 32-voice builds", golden)
        stub = read("tests/golden/stubs/sdkconfig.h")
        self.assertIn("#ifndef CONFIG_PRG32_AUDIO_MAX_VOICES", stub)


class RuntimeJsonTest(unittest.TestCase):
    def test_runtime_reports_voices_and_refusals(self) -> None:
        source = read("components/prg32/prg32_http_games.c")
        for field in ("voices", "reserve_refused"):
            self.assertIn(f'\\"{field}\\":%lu', source)
            self.assertIn(f"audio.{field}", source)


if __name__ == "__main__":
    unittest.main()
