"""Channel mix per bus and scheduled mix calls on the ABI and build side
(Phase D increment 13, ABI 1.14).

The five calls, their feature bit audio_mix, the compatible 1.13 hash, the
mix-mode constants, the shared mix the music bus keeps, the reset at a
cartridge load, the new scheduled kinds, and the runtime field. The engine's
rules themselves are checked by the golden harness
(tests/golden/harness_audio.c, audio_mix.txt and audio_mix_schedule_*.pcm).
See docs/software/audio_engine.md#channel-mix-per-bus.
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
    "prg32_audio_set_mix_mode",
    "prg32_audio_set_channel_volume_at",
    "prg32_audio_set_channel_pan_at",
    "prg32_audio_set_bus_volume_at",
    "prg32_audio_set_tempo_at",
]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


class AbiTest(unittest.TestCase):
    def test_calls_are_appended_behind_the_feature(self) -> None:
        self.assertEqual(IMPORT_NAMES[165:170], NEW_CALLS)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        functions = {fn["name"]: fn for fn in manifest["functions"]}
        for name in NEW_CALLS:
            self.assertEqual(functions[name]["feature"], "audio_mix")
            self.assertEqual(functions[name]["return"], "int")
        self.assertEqual(functions["prg32_audio_set_channel_pan_at"]["args"],
                         ["uint32_t", "uint8_t", "int8_t"])
        self.assertEqual(functions["prg32_audio_set_tempo_at"]["args"],
                         ["uint32_t", "uint16_t"])

    def test_abi_1_14_keeps_1_13_cartridges_loadable(self) -> None:
        self.assertGreaterEqual(ABI_MINOR, 14)
        self.assertIn(0x22F1DAAE, COMPATIBLE_ABI_HASHES)

    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_mix"], 1 << 17)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_MIX\s+\(1u << 17\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_MIX", provided)

    def test_calls_are_kept_in_the_firmware_image(self) -> None:
        exports = read("components/prg32/prg32_abi_exports.c")
        for name in NEW_CALLS:
            self.assertIn(f"(prg32_any_fn_t){name},", exports)

    def test_public_constants(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio.h")
        self.assertRegex(header, r"#define PRG32_AUDIO_MIX_SHARED\s+0u")
        self.assertRegex(header, r"#define PRG32_AUDIO_MIX_PER_BUS\s+1u")


class EngineTest(unittest.TestCase):
    def test_music_bus_keeps_the_shared_mix(self) -> None:
        """Only the SFX bus's tables switch, so the tracker and the MOD player
        (which write channel_volume and channel_pan) need no change, and the
        shared mode is the legacy engine exactly."""
        internal = read("components/prg32_audio/audio_internal.h")
        for name in ("prg32_audio_mix_volume", "prg32_audio_mix_pan"):
            body = internal[internal.index(name):]
            body = body[:body.index("\n}\n")]
            self.assertIn("PRG32_AUDIO_MIX_PER_BUS", body)
            self.assertIn("bus == PRG32_AUDIO_BUS_SFX", body)

    def test_mixer_reads_the_voice_bus_mix(self) -> None:
        mixer = read("components/prg32_audio/audio_mixer.c")
        mix = function_body(mixer, "static int32_t mix_voice_sample(")
        self.assertNotIn("g_prg32_audio.channel_volume[channel]", mix)
        self.assertEqual(mix.count("prg32_audio_mix_volume(voice->bus)[channel]"), 2)

    def test_tracker_uses_the_music_mix(self) -> None:
        tracker = read("components/prg32_audio/audio_tracker.c")
        self.assertIn("prg32_audio_set_channel_volume_bus(event->arg0, event->arg1,", tracker)
        self.assertIn("prg32_audio_set_channel_pan_bus(event->arg0, (int8_t)event->arg1,",
                      tracker)
        self.assertIn("prg32_audio_mix_volume(PRG32_AUDIO_BUS_MUSIC)[channel]", tracker)

    def test_a_load_returns_to_the_shared_mix(self) -> None:
        assets = read("components/prg32_audio/audio_assets.c")
        reset = function_body(assets, "void prg32_audio_reset_buses_locked(")
        self.assertIn("g_prg32_audio.mix_mode = PRG32_AUDIO_MIX_SHARED;", reset)

    def test_scheduled_kinds_run_the_immediate_calls(self) -> None:
        schedule = read("components/prg32_audio/audio_schedule.c")
        run = function_body(schedule, "void prg32_audio_schedule_run(")
        for kind, call in (("CHANNEL_VOLUME", "prg32_audio_set_channel_volume("),
                           ("CHANNEL_PAN", "prg32_audio_set_channel_pan("),
                           ("BUS_VOLUME", "prg32_audio_set_bus_volume("),
                           ("TEMPO", "prg32_audio_set_tempo(")):
            case = run[run.index(f"case PRG32_AUDIO_SCHEDULED_{kind}:"):]
            self.assertIn(call, case[:case.index("break;")])

    def test_runtime_reports_the_mix_mode(self) -> None:
        source = read("components/prg32/prg32_http_games.c")
        self.assertIn('\\"mix_mode\\":%lu', source)
        self.assertIn("(unsigned long)audio.mix_mode", source)
        self.assertIn("uint32_t mix_mode;",
                      read("components/prg32_audio/include/prg32_audio_stats.h"))

    def test_golden_vectors_cover_the_mix(self) -> None:
        vectors = json.loads(read("tests/golden/vectors.json"))
        vectors = vectors.get("vectors", vectors)
        for name in ("audio_mix.txt", "audio_mix_schedule_mono.pcm",
                     "audio_mix_schedule_stereo.pcm"):
            self.assertIn(name, vectors)


if __name__ == "__main__":
    unittest.main()
