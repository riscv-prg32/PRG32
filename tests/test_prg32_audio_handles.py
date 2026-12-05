"""Voice handles, sample release and safe unload on the ABI, firmware and
build side (Phase D increment 14, ABI 1.15).

The nine calls, their feature bit audio_handles, the compatible 1.14 hash,
the error constants, the generation every start advances, the stale-handle
counter in /api/runtime, the MOD order-table check, and the order of the
firmware's cartridge load and unload. The engine's rules themselves are
checked by the golden harness (tests/golden/harness_audio.c,
audio_handles.txt and audio_handles_*.pcm) and the firmware's load order by
cart_storage.txt. See docs/software/audio_engine.md#voice-handles.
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
    "prg32_audio_play_sample_handle",
    "prg32_audio_note_handle",
    "prg32_audio_voice_playing",
    "prg32_audio_voice_stop",
    "prg32_audio_voice_release",
    "prg32_audio_voice_set_volume",
    "prg32_audio_voice_set_pan",
    "prg32_audio_voice_set_pitch",
    "prg32_audio_release_sample",
]


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


class AbiTest(unittest.TestCase):
    def test_calls_are_appended_behind_the_feature(self) -> None:
        self.assertEqual(IMPORT_NAMES[170:179], NEW_CALLS)
        manifest = json.loads(read("prg32/abi/prg32_abi.json"))
        functions = {fn["name"]: fn for fn in manifest["functions"]}
        for name in NEW_CALLS:
            self.assertEqual(functions[name]["feature"], "audio_handles")
            self.assertEqual(functions[name]["return"], "int")
        self.assertEqual(functions["prg32_audio_note_handle"]["args"],
                         ["uint8_t", "uint8_t", "uint8_t", "uint8_t", "uint32_t"])
        self.assertEqual(functions["prg32_audio_voice_set_pan"]["args"], ["int", "int8_t"])

    def test_abi_1_15_keeps_1_14_cartridges_loadable(self) -> None:
        self.assertGreaterEqual(ABI_MINOR, 15)
        self.assertIn(0xE9738F6C, COMPATIBLE_ABI_HASHES)

    def test_feature_bit_matches_the_firmware(self) -> None:
        self.assertEqual(FEATURE_BITS["audio_handles"], 1 << 18)
        self.assertRegex(read("components/prg32/include/prg32_abi.h"),
                         r"#define PRG32_FEATURE_AUDIO_HANDLES\s+\(1u << 18\)")
        table = read("components/prg32/prg32_abi_table.c")
        provided = re.search(r"\.provided_features = (.*?),\n", table, re.DOTALL).group(1)
        self.assertIn("PRG32_FEATURE_AUDIO_HANDLES", provided)

    def test_calls_are_kept_in_the_firmware_image(self) -> None:
        exports = read("components/prg32/prg32_abi_exports.c")
        for name in NEW_CALLS:
            self.assertIn(f"(prg32_any_fn_t){name},", exports)

    def test_public_constants(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio.h")
        self.assertRegex(header, r"#define PRG32_AUDIO_LOSS_STALE\s+6u")
        self.assertRegex(header, r"#define PRG32_AUDIO_LOSS_KINDS\s+7u")
        self.assertRegex(header, r"#define PRG32_AUDIO_VOICE_ERR_STALE\s+\(-1\)")
        self.assertRegex(header, r"#define PRG32_AUDIO_VOICE_ERR_RESERVED\s+\(-2\)")
        self.assertRegex(header, r"#define PRG32_AUDIO_VOICE_ERR_KIND\s+\(-3\)")


class EngineTest(unittest.TestCase):
    def test_every_start_advances_the_generation(self) -> None:
        """start_voice and the MOD player's start both clear the voice through
        voice_clear_for_start; a plain memset would reset the generation and
        give an old handle back to a new sound."""
        mixer = read("components/prg32_audio/audio_mixer.c")
        start = function_body(mixer, "static int start_voice(")
        mod = function_body(mixer, "int prg32_audio_mod_voice_start_locked(")
        for body in (start, mod):
            self.assertIn("voice_clear_for_start(voice);", body)
            self.assertNotIn("memset(voice", body)

    def test_handle_and_start_under_one_lock(self) -> None:
        mixer = read("components/prg32_audio/audio_mixer.c")
        for signature in ("int prg32_audio_play_sample_handle(",
                          "int prg32_audio_note_handle("):
            body = function_body(mixer, signature)
            self.assertEqual(body.count("prg32_audio_lock();"), 1)
            self.assertLess(body.index("prg32_audio_lock();"), body.index("handle_result("))
            self.assertLess(body.index("handle_result("), body.index("prg32_audio_unlock();"))

    def test_mod_checks_its_order_table_at_every_row(self) -> None:
        mod = read("components/prg32_audio/audio_mod.c")
        row = function_body(mod, "static bool read_row(void) {")
        self.assertIn("if (M.orders[M.order] >= M.pattern_count) {", row)

    def test_runtime_reports_stale_handles(self) -> None:
        source = read("components/prg32/prg32_http_games.c")
        self.assertIn('\\"stale_handles\\":%lu', source)
        self.assertIn("(unsigned long)audio.stale_handles", source)
        self.assertIn("PRG32_AUDIO_LOSS_STALE", read("components/prg32_audio/audio.c"))

    def test_golden_vectors_cover_the_handles(self) -> None:
        vectors = json.loads(read("tests/golden/vectors.json"))
        vectors = vectors.get("vectors", vectors)
        for name in ("audio_handles.txt", "audio_handles_mono.pcm",
                     "audio_handles_stereo.pcm"):
            self.assertIn(name, vectors)


class FirmwareTest(unittest.TestCase):
    def test_load_clears_the_old_audio_before_copying_code(self) -> None:
        cart = read("components/prg32/prg32_cart.c")
        load = function_body(cart, "static int load_image_locked(")
        self.assertLess(load.index("prg32_audio_clear_assets();"),
                        load.index("memset(prg32_cart_exec"))

    def test_unload_clears_the_audio(self) -> None:
        cart = read("components/prg32/prg32_cart.c")
        unload = function_body(cart, "void prg32_cart_unload(void) {")
        self.assertIn("prg32_audio_clear_assets();", unload)
        self.assertNotIn("prg32_audio_stop_all();", unload)


if __name__ == "__main__":
    unittest.main()
