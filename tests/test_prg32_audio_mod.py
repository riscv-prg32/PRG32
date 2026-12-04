"""MOD playback on the ABI and build side (Phase D increment 9, ABI 1.13).

The three calls, their feature bit audio_mod, the compatible 1.12 hash, the
error values a cartridge reads, the player built into the firmware and the
golden harness, its hooks in the render step, and the calls that stop it. The
player's rules themselves are checked by the golden harness
(tests/golden/harness_audio.c, audio_mod.txt and audio_mod_*.pcm). See
docs/software/audio_engine.md#mod-playback.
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
    "prg32_audio_mod_play",
    "prg32_audio_mod_stop",
    "prg32_audio_mod_position",
]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


class AbiTest(unittest.TestCase):
    def test_calls_are_appended_behind_the_feature(self) -> None:
        self.assertEqual(IMPORT_NAMES[162:165], NEW_CALLS)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        functions = {fn["name"]: fn for fn in manifest["functions"]}
        for name in NEW_CALLS:
            self.assertEqual(functions[name]["feature"], "audio_mod")
        self.assertEqual(functions["prg32_audio_mod_play"]["args"],
                         ["const uint8_t *", "uint32_t", "uint8_t"])

    def test_abi_1_13_keeps_1_12_cartridges_loadable(self) -> None:
        self.assertGreaterEqual(ABI_MINOR, 13)
        self.assertIn(0x544D8242, COMPATIBLE_ABI_HASHES)

    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_mod"], 1 << 14)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_MOD\s+\(1u << 14\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_MOD", provided)

    def test_calls_are_kept_in_the_firmware_image(self) -> None:
        exports = read("components/prg32/prg32_abi_exports.c")
        for name in NEW_CALLS:
            self.assertIn(f"(prg32_any_fn_t){name},", exports)

    def test_public_constants(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio.h")
        for name, value in (("LOOP", r"\(1u << 0\)"), ("ERR_ARGS", r"\(-1\)"),
                            ("ERR_FORMAT", r"\(-2\)"), ("ERR_TRUNCATED", r"\(-3\)"),
                            ("ERR_SAMPLE", r"\(-4\)"), ("STOPPED", r"0xffffffffu")):
            self.assertRegex(header, rf"#define PRG32_AUDIO_MOD_{name}\s+{value}")


class EngineTest(unittest.TestCase):
    def test_player_is_built_with_the_engine(self) -> None:
        self.assertIn('"audio_mod.c"', read("components/prg32_audio/CMakeLists.txt"))
        self.assertIn('AUDIO / "audio_mod.c"', read("tests/golden/golden.py"))

    def test_render_step_runs_the_player(self) -> None:
        mixer = read("components/prg32_audio/audio_mixer.c")
        self.assertIn("g_prg32_audio.mod.active", mixer)
        render = mixer[mixer.index("void prg32_audio_render("):]
        self.assertLess(render.index("prg32_audio_tracker_step(elapsed_ms);"),
                        render.index("prg32_audio_mod_step(elapsed_ms);"))
        self.assertLess(render.index("prg32_audio_mod_step(elapsed_ms);"),
                        render.index("prg32_audio_voices_step(elapsed_ms);"))

    def test_other_songs_stops_and_loads_stop_the_mod(self) -> None:
        tracker = read("components/prg32_audio/audio_tracker.c")
        play_track = tracker[tracker.index("void prg32_audio_play_track("):]
        self.assertIn("prg32_audio_mod_stop_locked();", play_track.split("\n}\n")[0])
        assets = read("components/prg32_audio/audio_assets.c")
        reset = assets[assets.index("static void reset_playback_locked("):]
        self.assertIn("prg32_audio_mod_stop_locked();", reset.split("\n}\n")[0])
        mixer = read("components/prg32_audio/audio_mixer.c")
        stop_all = mixer[mixer.index("void prg32_audio_stop_all("):]
        self.assertIn("prg32_audio_mod_stop_locked();", stop_all.split("\n}\n")[0])

    def test_player_allocates_nothing(self) -> None:
        source = read("components/prg32_audio/audio_mod.c")
        for call in ("malloc(", "calloc(", "heap_caps_", "free("):
            self.assertNotIn(call, source)

    def test_runtime_reports_the_mod_position(self) -> None:
        source = read("components/prg32/prg32_http_games.c")
        self.assertIn('\\"mod_position\\":%ld', source)
        self.assertIn("(long)audio.mod_position", source)
        stats = read("components/prg32_audio/include/prg32_audio_stats.h")
        self.assertIn("int32_t mod_position;", stats)

    def test_golden_vectors_cover_the_player(self) -> None:
        vectors = json.loads(read("tests/golden/vectors.json"))
        vectors = vectors.get("vectors", vectors)
        for name in ("audio_mod.txt", "audio_mod_mono.pcm", "audio_mod_stereo.pcm"):
            self.assertIn(name, vectors)


if __name__ == "__main__":
    unittest.main()
