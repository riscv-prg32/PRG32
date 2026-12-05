"""Long samples on the build side (Phase D increment 10, finding 10).

The audio_long_samples feature bit, which adds no ABI table entries (the ABI
stays 1.13), the cartridge build requiring it for an AUDIO block with a sample
of more than 65535 samples, the engine's 64-bit voice positions, and the MOD
parser no longer refusing long samples. The engine's behaviour is checked by
the golden harness (tests/golden/harness_audio.c, audio_long.txt). See
docs/software/audio_engine.md#long-samples and docs/tools/audio.md#long-samples.
"""
from __future__ import annotations

import json
from pathlib import Path
import re
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))

from test_prg32_wav_import import audio_pack  # noqa: E402
from prg32.abi.abi_generated import (  # noqa: E402
    ABI_HASH, ABI_MINOR, COMPATIBLE_ABI_HASHES, FEATURE_BITS)
from prg32.cartridge.build_cartridge import audio_block_features  # noqa: E402


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


class FeatureBitTest(unittest.TestCase):
    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_long_samples"], 1 << 15)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_LONG_SAMPLES\s+\(1u << 15\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_LONG_SAMPLES", provided)

    def test_abi_stays_1_13(self) -> None:
        """A feature bit without table entries changes neither the minor nor
        the hash: ABI 1.13 (0x22f1daae) gained only the bit. Later minors
        (1.14, increment 13) keep 1.13 cartridges loadable."""
        self.assertGreaterEqual(ABI_MINOR, 13)
        self.assertTrue(ABI_HASH == 0x22F1DAAE or 0x22F1DAAE in COMPATIBLE_ABI_HASHES)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        self.assertFalse(any(fn.get("feature") == "audio_long_samples"
                             for fn in manifest["functions"]))


class CartridgeBuildTest(unittest.TestCase):
    def block(self, lengths: list[int], bits16: int | None = None) -> bytes:
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            samples = []
            for index, length in enumerate(lengths):
                file = folder / f"s{index}.raw"
                if index == bits16:
                    file.write_bytes(struct.pack(f"<{length}h", *([0] * length)))
                    samples.append({"file": file.name, "bits": 16})
                else:
                    file.write_bytes(bytes(length))
                    samples.append({"file": file.name})
            return audio_pack.pack_audio({"samples": samples}, folder)

    def test_short_samples_need_nothing(self) -> None:
        self.assertEqual(audio_block_features(self.block([100, 65535])), 0)

    def test_a_sample_over_65535_requires_the_feature(self) -> None:
        self.assertEqual(audio_block_features(self.block([100, 65536])),
                         FEATURE_BITS["audio_long_samples"])

    def test_lengths_count_samples_not_bytes(self) -> None:
        """A 16-bit sample of 40000 samples (80000 bytes) is short; one of
        70000 samples needs both bits."""
        self.assertEqual(audio_block_features(self.block([40000], bits16=0)),
                         FEATURE_BITS["audio_pcm16"])
        self.assertEqual(audio_block_features(self.block([70000], bits16=0)),
                         FEATURE_BITS["audio_pcm16"] | FEATURE_BITS["audio_long_samples"])


class EngineSourceTest(unittest.TestCase):
    def test_voice_positions_are_64_bit(self) -> None:
        voice = read("components/prg32_audio/audio_internal.h")
        self.assertIn("uint64_t position_fp;", voice)
        mixer = read("components/prg32_audio/audio_mixer.c")
        self.assertIn("uint64_t loop_end_fp = (uint64_t)voice->loop_end", mixer)

    def test_mod_parser_no_longer_refuses_long_samples(self) -> None:
        player = read("components/prg32_audio/audio_mod.c")
        self.assertNotIn("return PRG32_AUDIO_MOD_ERR_SAMPLE", player)
        self.assertNotIn("MOD_MAX_SAMPLE_BYTES", player)
        # The value stays in the public header: older firmware returns it.
        self.assertRegex(read("components/prg32_audio/include/prg32_audio.h"),
                         r"#define PRG32_AUDIO_MOD_ERR_SAMPLE\s+\(-4\)")

    def test_golden_vectors_cover_long_samples(self) -> None:
        vectors = json.loads(read("tests/golden/vectors.json"))
        vectors = vectors.get("vectors", vectors)
        self.assertIn("audio_long.txt", vectors)
        harness = read("tests/golden/harness_audio.c")
        self.assertIn("scenario_long_checks(dir);", harness)


if __name__ == "__main__":
    unittest.main()
