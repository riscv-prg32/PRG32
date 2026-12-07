"""The full MOD player on the build side (Phase D increment 12).

The audio_mod_extended feature bit, which adds no ABI table entries (the ABI
stays 1.13), the new PRG32_AUDIO_MOD_ERR_CHANNELS result, and the MOD Demo
cartridge requiring the bit. The player itself is checked by the golden
harness (tests/golden/harness_audio.c: audio_mod_ext.txt, audio_mod8_*.pcm,
audio_mod32.txt). See docs/software/audio_engine.md#mod-playback.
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
    ABI_HASH, ABI_MINOR, COMPATIBLE_ABI_HASHES, FEATURE_BITS)


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


class FeatureBitTest(unittest.TestCase):
    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_mod_extended"], 1 << 16)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_MOD_EXTENDED\s+\(1u << 16\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_MOD_EXTENDED", provided)

    def test_abi_stays_1_13(self) -> None:
        """A feature bit without table entries changes neither the minor nor
        the hash: ABI 1.13 (0x22f1daae) gained only the bit. Later minors
        (1.14, increment 13) keep 1.13 cartridges loadable."""
        self.assertGreaterEqual(ABI_MINOR, 13)
        self.assertTrue(ABI_HASH == 0x22F1DAAE or 0x22F1DAAE in COMPATIBLE_ABI_HASHES)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        self.assertFalse(any(fn.get("feature") == "audio_mod_extended"
                             for fn in manifest["functions"]))

    def test_channels_error(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio.h")
        self.assertRegex(header, r"#define PRG32_AUDIO_MOD_ERR_CHANNELS\s+\(-5\)")
        self.assertIn("PRG32_AUDIO_MOD_ERR_CHANNELS", read("components/prg32_audio/audio_mod.c"))


class PlayerSourceTest(unittest.TestCase):
    def test_no_effect_left_unread(self) -> None:
        """Every E command is handled on the row (a case) or on later ticks
        (ex == 0xN); EFx, the last, since Phase D increment 19."""
        source = read("components/prg32_audio/audio_mod.c")
        for sub in "0123456789abcdef":
            self.assertRegex(source, rf"case 0x{sub}:|ex == 0x{sub}\b", f"E{sub.upper()}x")
        self.assertIn("EFx (ProTracker's \"invert loop\", increment 19)", source)
        # EFx steps on its own row and on every later tick, and the mixer
        # reads the inverted bytes.
        self.assertEqual(source.count("funk_update(ch);"), 2)
        self.assertIn("prg32_audio_mod_funk_mask(sample, index)",
                      read("components/prg32_audio/audio_mixer.c"))

    def test_channel_state_follows_the_voice_count(self) -> None:
        internal = read("components/prg32_audio/audio_internal.h")
        self.assertIn("#define PRG32_AUDIO_MOD_MAX_CHANNELS ((uint8_t)CONFIG_PRG32_AUDIO_MAX_VOICES)",
                      internal)
        self.assertIn("prg32_audio_mod_channel_t ch[PRG32_AUDIO_MOD_MAX_CHANNELS];", internal)


class ModDemoCartridgeTest(unittest.TestCase):
    def test_build_requires_the_feature(self) -> None:
        build = read("cartridges/moddemo/scripts/build.sh")
        self.assertIn("--required-feature audio_mod_extended", build)
        self.assertIn("--portable", build)

    def test_song_header_is_current(self) -> None:
        sys.path.insert(0, str(ROOT / "cartridges" / "moddemo" / "scripts"))
        import make_song  # noqa: E402
        self.assertEqual(read("cartridges/moddemo/src/moddemo_song.h"),
                         make_song.header_text(make_song.build()))


if __name__ == "__main__":
    unittest.main()
