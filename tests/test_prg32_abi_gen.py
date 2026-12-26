from __future__ import annotations

import json
import re
import subprocess
import tempfile
from pathlib import Path
import unittest

from prg32.abi.abi_gen import PLACEHOLDER_NOTE, abi_hash, feature_value, load_abi


def as_before_retirement(abi: dict) -> dict:
    """The table with the retired buzzer slots as the functions they were (ABI 1.18), so the
    prefix hashes of earlier minors can be recomputed."""
    return {**abi, "functions": [{k: v for k, v in fn.items() if k != "retired"} for fn in abi["functions"]]}


ROOT = Path(__file__).resolve().parents[1]
ABI_JSON = ROOT / "prg32/abi/prg32_abi.json"
HEADERS = [ROOT / "components/prg32/include", ROOT / "components/prg32_audio/include"]


def header_prototypes() -> str:
    """All public headers as one line, without comments or preprocessor lines."""
    text = ""
    for folder in HEADERS:
        for header in sorted(folder.glob("*.h")):
            text += "\n" + header.read_text(encoding="utf-8")
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    text = re.sub(r"^\s*#[^\n]*", " ", text, flags=re.M)
    return re.sub(r"\s+", " ", text)


def normalize_pointer(text: str) -> str:
    return re.sub(r"\s*\*", " *", text.strip())


def parameter_type(parameter: str) -> str | None:
    """`const char *name` -> `const char *`; `void` -> None."""
    parameter = parameter.strip()
    if parameter in ("", "void"):
        return None
    match = re.match(r"^(.*[\s*])\w+$", parameter)
    return normalize_pointer(match.group(1) if match else parameter)


def declared_signature(source: str, name: str) -> tuple[str, list[str]] | None:
    match = re.search(
        r"(?:^|[;}{])\s*((?:[\w*]+\s+)*?[\w*]+\s*\**)\s*\b" + name + r"\s*\(([^;{]*?)\)\s*;",
        source,
    )
    if not match:
        return None
    args = [parameter_type(p) for p in match.group(2).split(",")]
    return normalize_pointer(match.group(1)), [a for a in args if a is not None]


class AbiGeneratorTests(unittest.TestCase):
    def test_generated_files_are_current(self) -> None:
        result = subprocess.run(
            ["python3", "-m", "prg32", "abi", "check"],
            cwd=ROOT,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_json_signatures_match_the_headers(self) -> None:
        # The JSON signatures feed the ABI hash, so they must describe the real
        # functions; before ABI 1.8 the first 124 entries were void(void).
        source = header_prototypes()
        for fn in json.loads(ABI_JSON.read_text(encoding="utf-8"))["functions"]:
            if fn.get("retired"):
                continue  # retired entries are no longer declared anywhere public
            with self.subTest(function=fn["name"]):
                self.assertEqual(
                    declared_signature(source, fn["name"]),
                    (fn["return"], fn["args"]),
                )

    def test_every_function_has_a_real_note(self) -> None:
        abi = json.loads(ABI_JSON.read_text(encoding="utf-8"))
        abi["functions"][0]["notes"] = PLACEHOLDER_NOTE
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "abi.json"
            path.write_text(json.dumps(abi), encoding="utf-8")
            with self.assertRaises(SystemExit) as raised:
                load_abi(path)
        self.assertIn("prg32_ticks_ms", str(raised.exception))

    def test_axis_functions_are_appended_and_older_cartridges_stay_compatible(self) -> None:
        abi = load_abi(ABI_JSON)
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[140:144],
            ["prg32_input_axis_x", "prg32_input_axis_y",
             "prg32_input_axes_raw", "prg32_input_has_analog"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 18)
        # ABI 1.6 and 1.7 cartridges declare 0x260f6136 and 0xb3845925; their
        # 139 and 140 entries are unchanged prefixes of this table, apart from
        # the retired buzzer slots.
        self.assertEqual(names[139], "prg32_multiplayer_local_player_id")
        self.assertIn("0x260f6136", abi["compatible_hashes"])
        self.assertIn("0xb3845925", abi["compatible_hashes"])
        self.assertIn("0x71b93e23", abi["compatible_hashes"])
        self.assertNotEqual(abi_hash(abi), 0x260F6136)

    def test_save_functions_are_appended_as_abi_1_9(self) -> None:
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[144:151],
            ["prg32_save_write", "prg32_save_read", "prg32_save_exists",
             "prg32_save_size", "prg32_save_delete", "prg32_save_info",
             "prg32_save_caps"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 9)
        self.assertTrue(all(fn["feature"] == "saves" for fn in abi["functions"][144:151]))
        # ABI 1.8 cartridges declare 0x71b93e23, the unchanged 144-entry prefix.
        self.assertIn("0x71b93e23", abi["compatible_hashes"])

    def test_audio_bus_functions_are_appended_as_abi_1_10(self) -> None:
        """Phase D increment 6. The first 151 entries with minor 9 are ABI 1.9
        exactly, so its cartridges (0x37657de4) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[151:155],
            ["prg32_audio_set_bus_volume", "prg32_audio_set_channel_bus",
             "prg32_audio_loss_count", "prg32_audio_free_voices"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 10)
        self.assertTrue(all(fn["feature"] == "audio_buses" for fn in abi["functions"][151:155]))
        prefix = dict(abi, minor=9, functions=abi["functions"][:151])
        self.assertEqual(abi_hash(prefix), 0x37657DE4)
        self.assertIn("0x37657de4", abi["compatible_hashes"])

    def test_audio_schedule_functions_are_appended_as_abi_1_11(self) -> None:
        """Phase D increment 7. The first 155 entries with minor 10 are ABI
        1.10 exactly, so its cartridges (0x0c8e97ea) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[155:159],
            ["prg32_audio_clock_ms", "prg32_audio_note_at", "prg32_audio_note_off_at",
             "prg32_audio_play_sample_at"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 11)
        self.assertTrue(all(fn["feature"] == "audio_schedule" for fn in abi["functions"][155:159]))
        prefix = dict(abi, minor=10, functions=abi["functions"][:155])
        self.assertEqual(abi_hash(prefix), 0x0C8E97EA)
        self.assertIn("0x0c8e97ea", abi["compatible_hashes"])

    def test_audio_voice_functions_are_appended_as_abi_1_12(self) -> None:
        """Phase D increment 8. The first 159 entries with minor 11 are ABI
        1.11 exactly, so its cartridges (0xa54883e7) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[159:162],
            ["prg32_audio_voice_count", "prg32_audio_reserve_voices", "prg32_audio_bus_voices"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 12)
        self.assertTrue(all(fn["feature"] == "audio_voices" for fn in abi["functions"][159:162]))
        prefix = dict(abi, minor=11, functions=abi["functions"][:159])
        self.assertEqual(abi_hash(prefix), 0xA54883E7)
        self.assertIn("0xa54883e7", abi["compatible_hashes"])

    def test_audio_mod_functions_are_appended_as_abi_1_13(self) -> None:
        """Phase D increment 9. The first 162 entries with minor 12 are ABI
        1.12 exactly, so its cartridges (0x544d8242) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[162:165],
            ["prg32_audio_mod_play", "prg32_audio_mod_stop", "prg32_audio_mod_position"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 13)
        self.assertTrue(all(fn["feature"] == "audio_mod" for fn in abi["functions"][162:165]))
        prefix = dict(abi, minor=12, functions=abi["functions"][:162])
        self.assertEqual(abi_hash(prefix), 0x544D8242)
        self.assertIn("0x544d8242", abi["compatible_hashes"])

    def test_audio_mix_functions_are_appended_as_abi_1_14(self) -> None:
        """Phase D increment 13. The first 165 entries with minor 13 are ABI
        1.13 exactly, so its cartridges (0x22f1daae) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[165:170],
            ["prg32_audio_set_mix_mode", "prg32_audio_set_channel_volume_at",
             "prg32_audio_set_channel_pan_at", "prg32_audio_set_bus_volume_at",
             "prg32_audio_set_tempo_at"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 14)
        self.assertTrue(all(fn["feature"] == "audio_mix" for fn in abi["functions"][165:170]))
        prefix = dict(abi, minor=13, functions=abi["functions"][:165])
        self.assertEqual(abi_hash(prefix), 0x22F1DAAE)
        self.assertIn("0x22f1daae", abi["compatible_hashes"])

    def test_audio_handle_functions_are_appended_as_abi_1_15(self) -> None:
        """Phase D increment 14. The first 170 entries with minor 14 are ABI
        1.14 exactly, so its cartridges (0xe9738f6c) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(
            names[170:179],
            ["prg32_audio_play_sample_handle", "prg32_audio_note_handle",
             "prg32_audio_voice_playing", "prg32_audio_voice_stop",
             "prg32_audio_voice_release", "prg32_audio_voice_set_volume",
             "prg32_audio_voice_set_pan", "prg32_audio_voice_set_pitch",
             "prg32_audio_release_sample"],
        )
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 15)
        self.assertTrue(all(fn["feature"] == "audio_handles"
                            for fn in abi["functions"][170:179]))
        prefix = dict(abi, minor=14, functions=abi["functions"][:170])
        self.assertEqual(abi_hash(prefix), 0xE9738F6C)
        self.assertIn("0xe9738f6c", abi["compatible_hashes"])

    def test_read_key_and_mouse_are_appended_as_abi_1_16(self) -> None:
        """Phase E. The first 179 entries with minor 15 are ABI 1.15 exactly,
        so its cartridges (0x202d7587) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(names[179:181], ["prg32_read_key", "prg32_read_mouse"])
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 16)
        entry = abi["functions"][179]
        self.assertEqual((entry["return"], entry["args"], entry["feature"]),
                         ("uint16_t", [], "read_key"))
        entry = abi["functions"][180]
        self.assertEqual((entry["return"], entry["args"], entry["feature"]),
                         ("int", ["prg32_mouse_t *"], "read_mouse"))
        prefix = dict(abi, minor=15, functions=abi["functions"][:179])
        self.assertEqual(abi_hash(prefix), 0x202D7587)
        self.assertIn("0x202d7587", abi["compatible_hashes"])

    def test_debug_is_appended_as_abi_1_17(self) -> None:
        """PR #60. The first 181 entries with minor 16 are ABI 1.16 exactly,
        so its cartridges (0x61cd4735) stay loadable."""
        abi = as_before_retirement(load_abi(ABI_JSON))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(names[181:182], ["prg32_debug"])
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 17)
        entry = abi["functions"][181]
        self.assertEqual((entry["return"], entry["args"], entry["feature"]),
                         ("void", ["const char *", "..."], "core"))
        prefix = dict(abi, minor=16, functions=abi["functions"][:181])
        self.assertEqual(abi_hash(prefix), 0x61CD4735)
        self.assertIn("0x61cd4735", abi["compatible_hashes"])

    def test_sd_files_are_appended_as_abi_1_19(self) -> None:
        """2026-12-13. The first 182 entries with minor 18 (the buzzer calls
        retired) are ABI 1.18 exactly, so its cartridges (0x09996dc8) stay
        loadable; the nine microSD file calls follow them."""
        abi = load_abi(ABI_JSON)
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(names[182:191], [
            "prg32_sd_available", "prg32_sd_open", "prg32_sd_read",
            "prg32_sd_write", "prg32_sd_seek", "prg32_sd_close",
            "prg32_sd_size", "prg32_sd_delete", "prg32_sd_list"])
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 19)
        self.assertTrue(all(fn["feature"] == "sd_files"
                            for fn in abi["functions"][182:191]))
        self.assertEqual([(fn["return"], fn["args"]) for fn in abi["functions"][182:191]], [
            ("int", []),
            ("int", ["const char *", "uint32_t"]),
            ("int", ["int", "void *", "uint32_t"]),
            ("int", ["int", "const void *", "uint32_t"]),
            ("int", ["int", "uint32_t"]),
            ("int", ["int"]),
            ("int", ["const char *"]),
            ("int", ["const char *"]),
            ("int", ["uint32_t", "char *", "uint32_t"]),
        ])
        prefix = dict(abi, minor=18, functions=abi["functions"][:182])
        self.assertEqual(abi_hash(prefix), 0x09996DC8)
        self.assertIn("0x09996dc8", abi["compatible_hashes"])

    def test_sd_eof_is_appended_as_abi_1_20(self) -> None:
        """PR #65. The pull request put prg32_sd_eof after prg32_sd_read,
        which moved prg32_sd_write to prg32_sd_list; it is appended instead.
        The first 191 entries with minor 19 are ABI 1.19 exactly, so its
        cartridges (0x23d9dda4) stay loadable."""
        abi = load_abi(ABI_JSON)
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(names[184:192], [
            "prg32_sd_read", "prg32_sd_write", "prg32_sd_seek", "prg32_sd_close",
            "prg32_sd_size", "prg32_sd_delete", "prg32_sd_list", "prg32_sd_eof"])
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 20)
        entry = abi["functions"][191]
        self.assertEqual((entry["return"], entry["args"], entry["feature"]),
                         ("int", ["int"], "sd_files"))
        prefix = dict(abi, minor=19, functions=abi["functions"][:191])
        self.assertEqual(abi_hash(prefix), 0x23D9DDA4)
        self.assertIn("0x23d9dda4", abi["compatible_hashes"])

    def test_card_cartridges_and_web_are_appended_as_abi_1_21(self) -> None:
        """2026-12-25. The first 192 entries with minor 20 are ABI 1.20
        exactly, so its cartridges (0x5aa3dfdd) stay loadable; the two calls
        for cartridges on the card and the seven web calls follow them."""
        abi = load_abi(ABI_JSON)
        entries = abi["functions"][192:201]
        self.assertEqual([(fn["name"], fn["return"], fn["args"], fn["feature"]) for fn in entries], [
            ("prg32_cart_card_list", "int", ["uint32_t", "char *", "uint32_t"], "sd_carts"),
            ("prg32_cart_card_run", "int", ["const char *"], "sd_carts"),
            ("prg32_web_get", "int", ["const char *"], "web"),
            ("prg32_web_status", "int", [], "web"),
            ("prg32_web_size", "int", [], "web"),
            ("prg32_web_read", "int", ["uint32_t", "void *", "uint32_t"], "web"),
            ("prg32_web_url", "int", ["char *", "uint32_t"], "web"),
            ("prg32_web_close", "void", [], "web"),
            ("prg32_store_install", "int", ["const char *", "const char *", "int"], "web"),
        ])
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 21)
        prefix = dict(abi, minor=20, functions=abi["functions"][:192])
        self.assertEqual(abi_hash(prefix), 0x5AA3DFDD)
        self.assertIn("0x5aa3dfdd", abi["compatible_hashes"])
        self.assertEqual(feature_value("sd_carts"), 1 << 25)
        self.assertEqual(feature_value("web"), 1 << 26)

    def test_cart_icon_read_is_appended_as_abi_1_22(self) -> None:
        """2026-12-26. The first 201 entries with minor 21 are ABI 1.21
        exactly, so its cartridges (0xe87fa0c4) stay loadable."""
        abi = load_abi(ABI_JSON)
        entry = abi["functions"][201]
        self.assertEqual((entry["name"], entry["return"], entry["args"], entry["feature"]),
                         ("prg32_cart_icon_read", "int",
                          ["uint8_t", "uint32_t", "void *", "uint32_t"], "cart_icon"))
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 22)
        prefix = dict(abi, minor=21, functions=abi["functions"][:201])
        self.assertEqual(abi_hash(prefix), 0xE87FA0C4)
        self.assertIn("0xe87fa0c4", abi["compatible_hashes"])
        self.assertEqual(feature_value("cart_icon"), 1 << 27)
        header = (ROOT / "components/prg32/include/prg32_abi.h").read_text()
        self.assertIn("#define PRG32_FEATURE_CART_ICON (1u << 27)", header)
        table = (ROOT / "components/prg32/prg32_abi_table.c").read_text()
        self.assertIn("PRG32_FEATURE_CART_ICON", table)

    def test_key_modifiers_is_the_next_feature_bit(self) -> None:
        """ABI 1.20: Ctrl and Alt on typed keys, a bit without a table entry."""
        self.assertEqual(feature_value("sd_files"), 1 << 23)
        self.assertEqual(feature_value("key_modifiers"), 1 << 24)
        header = (ROOT / "components/prg32/include/prg32_abi.h").read_text()
        self.assertIn("#define PRG32_FEATURE_KEY_MODIFIERS (1u << 24)", header)
        table = (ROOT / "components/prg32/prg32_abi_table.c").read_text()
        self.assertIn("PRG32_FEATURE_KEY_MODIFIERS", table)


if __name__ == "__main__":
    unittest.main()
