"""Pin profile IDs (docs/usage/profiles.md#profile-ids).

Every profiles/sdkconfig.pins.<id> file is one firmware, named
brand_carrier_board_video_audio. These tests keep the name, the Kconfig
choice, the files of one board alike apart from their audio device, the
former names working, and the ID reported by the firmware in HELLO.
"""

import re
import unittest
from pathlib import Path

from prg32.utilities.pin_profiles import (
    BOARD_TARGETS,
    PIN_PROFILE_ALIASES,
    PIN_PROFILE_TARGETS,
    canonical_pin_profile,
    list_pin_profiles,
    parse_profile_id,
    pin_profile_target,
    profile_for_audio,
    resolve_pin_profile,
)

ROOT = Path(__file__).resolve().parent.parent

# The values each field takes today. A new profile with a new brand, carrier,
# board, display, or audio device adds its value here and in
# docs/usage/profiles.md#profile-ids.
FIELDS = {
    "brand": {"prg32", "may", "waveshare", "olimex"},
    "carrier": {"pcb1", "breadboard1", "breadboard2", "pad", "maypad32", "none"},
    "board": {"esp32c6devkit", "esp32p4devkit", "esp32p4pc"},
    "video": {"ili9341", "lt8912b"},
    "audio": {"max98357a", "uda1334a", "es8311"},
}

# The lines that tell the audio device of a profile apart: the files of one
# brand, carrier, board, and video differ only in these (and in the ID).
AUDIO_DEVICE_KEYS = {
    "CONFIG_PRG32_AUDIO_UDA1334",
    "CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO",
    "CONFIG_PRG32_AUDIO_MODE_STEREO",
}


def settings(path: Path) -> dict:
    """The CONFIG_ lines of a profile file, without comments."""
    values = {}
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if line.startswith("CONFIG_") and "=" in line:
            key, value = line.split("=", 1)
            values[key] = value
    return values


class ProfileIdTests(unittest.TestCase):
    def setUp(self):
        self.profiles = list_pin_profiles()
        self.kconfig = (ROOT / "components/prg32/Kconfig").read_text(encoding="utf-8")

    def test_every_profile_file_is_named_by_an_id(self):
        self.assertGreaterEqual(len(self.profiles), 14)
        for name in self.profiles:
            with self.subTest(profile=name):
                parsed = parse_profile_id(name)
                self.assertIsNotNone(parsed, name)
                for field, values in FIELDS.items():
                    self.assertIn(getattr(parsed, field), values, field)
                self.assertEqual(str(parsed), name)

    def test_the_board_field_names_the_chip(self):
        for name in self.profiles:
            board = parse_profile_id(name).board
            self.assertEqual(pin_profile_target(name), BOARD_TARGETS[board], name)
        self.assertEqual(sorted(PIN_PROFILE_TARGETS),
                         sorted(n for n in self.profiles if BOARD_TARGETS[parse_profile_id(n).board] == "esp32p4"))

    def test_each_file_selects_its_own_kconfig_choice(self):
        for name, path in self.profiles.items():
            with self.subTest(profile=name):
                symbol = "PRG32_PIN_PROFILE_" + name.upper()
                values = settings(path)
                self.assertEqual(values.get(f"CONFIG_{symbol}"), "y")
                self.assertEqual(values.get("CONFIG_PRG32_PIN_PROFILE_NAME"), f'"{name}"')
                self.assertEqual(values.get("CONFIG_PRG32_PINS_CONFIGURED"), "y")
                choices = [k for k in values if k.startswith("CONFIG_PRG32_PIN_PROFILE_")
                           and k != "CONFIG_PRG32_PIN_PROFILE_NAME"]
                self.assertEqual(choices, [f"CONFIG_{symbol}"])
                entry = re.search(rf"^config {symbol}\n(.*?)(?=^\S|^config )", self.kconfig, re.M | re.S)
                self.assertIsNotNone(entry, symbol)
                self.assertIn(f'bool "{name} (', entry.group(1))
                self.assertIn(f'default "{name}" if {symbol}\n', self.kconfig)
                if pin_profile_target(name) == "esp32p4":
                    self.assertIn("depends on IDF_TARGET_ESP32P4", entry.group(1))
                else:
                    self.assertNotIn("depends on", entry.group(1))

    def test_kconfig_offers_no_profile_without_a_file(self):
        offered = set(re.findall(r'^    default "([a-z0-9_]+)" if PRG32_PIN_PROFILE_', self.kconfig, re.M))
        self.assertEqual(offered, set(self.profiles))

    def test_the_audio_field_matches_the_device_the_file_selects(self):
        for name, path in self.profiles.items():
            values = settings(path)
            uda = values.get("CONFIG_PRG32_AUDIO_UDA1334") == "y"
            self.assertEqual(parse_profile_id(name).audio == "uda1334a", uda, name)
            if parse_profile_id(name).audio == "es8311":
                self.assertEqual(pin_profile_target(name), "esp32p4", name)

    def test_profiles_of_one_board_differ_only_in_the_audio_device(self):
        groups = {}
        for name, path in self.profiles.items():
            parsed = parse_profile_id(name)
            key = (parsed.brand, parsed.carrier, parsed.board, parsed.video)
            groups.setdefault(key, []).append((name, path))
        for key, members in groups.items():
            if len(members) < 2:
                continue
            shared = []
            for name, path in members:
                values = settings(path)
                values = {k: v for k, v in values.items()
                          if k not in AUDIO_DEVICE_KEYS
                          and k != "CONFIG_PRG32_PIN_PROFILE_NAME"
                          and not k.startswith("CONFIG_PRG32_PIN_PROFILE_")}
                shared.append((name, values))
            reference_name, reference = shared[0]
            for name, values in shared[1:]:
                self.assertEqual(values, reference, f"{name} differs from {reference_name} beyond audio")

    def test_each_file_names_a_hardware_document_that_names_the_id(self):
        for name, path in self.profiles.items():
            with self.subTest(profile=name):
                match = re.search(r"^# Hardware document: (docs/hardware/profiles/\S+\.md)$",
                                  path.read_text(encoding="utf-8"), re.M)
                self.assertIsNotNone(match)
                document = ROOT / match.group(1)
                self.assertTrue(document.is_file(), document)
                self.assertIn(name, document.read_text(encoding="utf-8"))

    def test_the_maypad32_uses_the_breadboard2_pins(self):
        # Stated by the user on 2026-12-17; not checked on a MAYpad32.
        may = settings(resolve_pin_profile("may_maypad32_esp32c6devkit_ili9341_max98357a"))
        breadboard2 = settings(resolve_pin_profile("breadboard2"))
        drop = lambda values: {k: v for k, v in values.items()
                               if not k.startswith("CONFIG_PRG32_PIN_PROFILE_")}
        self.assertEqual(drop(may), drop(breadboard2))


class FormerNameTests(unittest.TestCase):
    def test_every_former_name_builds_an_existing_profile(self):
        profiles = list_pin_profiles()
        for old, new in PIN_PROFILE_ALIASES.items():
            self.assertIn(new, profiles, old)
            self.assertEqual(resolve_pin_profile(old), profiles[new])
            self.assertNotIn(old, profiles, f"{old} must not be a file any more")

    def test_former_names_and_audio_pick_the_variant(self):
        self.assertEqual(canonical_pin_profile(" PCB1 "), "prg32_pcb1_esp32c6devkit_ili9341_max98357a")
        self.assertEqual(profile_for_audio("pcb1", "uda1334"), "prg32_pcb1_esp32c6devkit_ili9341_uda1334a")
        self.assertEqual(profile_for_audio("pcb1", "default"), "prg32_pcb1_esp32c6devkit_ili9341_max98357a")
        self.assertEqual(profile_for_audio("prg32_pcb1_esp32c6devkit_ili9341_uda1334a", "uda1334"),
                         "prg32_pcb1_esp32c6devkit_ili9341_uda1334a")
        self.assertEqual(profile_for_audio("myboard", "uda1334"), "myboard")
        for name in ("p4pc_olimex_hdmi", "may_maypad32_esp32c6devkit_ili9341_max98357a"):
            with self.assertRaisesRegex(ValueError, "no 'uda1334' variant"):
                profile_for_audio(name, "uda1334")
        with self.assertRaisesRegex(ValueError, "Unknown audio device"):
            profile_for_audio("pcb1", "pcm5102")

    def test_cmake_knows_the_same_former_names(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        pairs = dict(re.findall(r'^\s+"([a-z0-9_-]+)=([a-z0-9_]+)"\)?$', cmake, re.M))
        expected = dict(PIN_PROFILE_ALIASES)
        expected["prg32_pad"] = PIN_PROFILE_ALIASES["prg32-pad"]   # its old choice symbol
        self.assertEqual(pairs, expected)

    def test_the_build_script_maps_old_choice_symbols(self):
        from prg32.esp32c6.build_esp32c6 import LEGACY_CHOICE_SYMBOLS
        for symbol, profile in LEGACY_CHOICE_SYMBOLS.items():
            self.assertIn(profile, list_pin_profiles(), symbol)

    def test_the_release_flasher_knows_the_same_former_names(self):
        import sys
        sys.path.insert(0, str(ROOT / "tools"))
        import prg32_flash_release as flasher
        for old, new in PIN_PROFILE_ALIASES.items():
            group = next(g for g in flasher.PROFILE_NAME_GROUPS if new in g)
            self.assertIn(old, group)
            self.assertEqual(group[0], new)


class HelloProfileTests(unittest.TestCase):
    def test_hello_reports_the_profile_id(self):
        source = (ROOT / "components/prg32/prg32_usb_protocol.c").read_text(encoding="utf-8")
        hello = source[source.index("static void handle_hello("):]
        hello = hello[:hello.index("\n}\n")]
        self.assertIn('\\"profile\\":\\"%.63s\\",', hello)
        self.assertIn("CONFIG_PRG32_PIN_PROFILE_NAME,", hello)
        # The longest ID fits the field.
        self.assertLessEqual(max(len(name) for name in list_pin_profiles()), 63)

    def test_qemu_builds_report_qemu(self):
        kconfig = (ROOT / "components/prg32/Kconfig").read_text(encoding="utf-8")
        entry = kconfig[kconfig.index("config PRG32_PIN_PROFILE_NAME\n"):]
        entry = entry[:entry.index("\nconfig ", 1)]
        self.assertIn('default "qemu" if PRG32_DISPLAY_QEMU_RGB\n    default PRG32_DEFAULT_PIN_PROFILE', entry)
        smoke = (ROOT / "prg32/qemu/smoke_test.py").read_text(encoding="utf-8")
        self.assertIn('info.get("profile") != "qemu"', smoke)


if __name__ == "__main__":
    unittest.main()
