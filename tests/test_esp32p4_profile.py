"""The ESP32-P4 pin profile and CLI (Phase B bring-up, docs/usage/esp32p4.md).

A pin profile names GPIOs of one chip, so each build refuses the profiles of
the other chip; these tests keep that rule and the p4devkit1 wiring the user
supplied (docs/hardware/profiles/p4devkit1.md).
"""

import io
import re
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from prg32.utilities.pin_profiles import check_pin_profile_target, pin_profile_target


ROOT = Path(__file__).resolve().parent.parent


def kconfig_entry(path, name):
    """Return the text of one `config <name>` entry of a Kconfig file."""
    text = (ROOT / path).read_text()
    match = re.search(rf"^\s*config {name}\n(.*?)(?=^\s*(?:config|choice|endchoice|menu|endmenu|if|endif)\b|\Z)",
                      text, re.M | re.S)
    if match is None:
        raise AssertionError(f"{name} is missing from {path}")
    return match.group(1)


class PinProfileTargetTests(unittest.TestCase):
    def test_each_profile_names_its_chip(self):
        self.assertEqual(pin_profile_target("p4devkit1"), "esp32p4")
        self.assertEqual(pin_profile_target("profiles/sdkconfig.pins.p4devkit1"), "esp32p4")
        for name in ("breadboard1", "breadboard2", "pcb1"):
            self.assertEqual(pin_profile_target(name), "esp32c6")

    def test_a_build_refuses_the_other_chips_profile(self):
        check_pin_profile_target("p4devkit1", "esp32p4")
        check_pin_profile_target("pcb1", "esp32c6")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build -p p4devkit1"):
            check_pin_profile_target("p4devkit1", "esp32c6")
        with self.assertRaisesRegex(ValueError, "prg32 esp32c6 build -p pcb1"):
            check_pin_profile_target("pcb1", "esp32p4")

    def test_a_refused_p4_build_keeps_the_build_directory(self):
        from prg32.esp32p4 import build_esp32p4 as module
        args = SimpleNamespace(pin_profile="pcb1", debug=False, skip_target=True, no_erase_sdkconfig=False)
        with mock.patch.object(module, "erase_sdkconfigs") as erase, \
             mock.patch.object(module, "_idf") as idf, \
             redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit):
                module.build_esp32p4(args)
        erase.assert_not_called()
        idf.assert_not_called()


class P4ProfileFileTests(unittest.TestCase):
    def setUp(self):
        self.text = (ROOT / "profiles/sdkconfig.pins.p4devkit1").read_text()

    def test_kconfig_offers_the_profile_only_on_the_p4(self):
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_PIN_PROFILE_P4DEVKIT1")
        self.assertIn("depends on IDF_TARGET_ESP32P4", entry)
        self.assertIn("depends on IDF_TARGET_ESP32P4",
                      kconfig_entry("components/prg32_audio/Kconfig", "PRG32_AUDIO_ES8311"))

    def test_start_stays_required_on_every_other_profile(self):
        self.assertIn("default y", kconfig_entry("components/prg32/Kconfig", "PRG32_START_BUTTON_REQUIRED"))
        self.assertIn("CONFIG_PRG32_START_BUTTON_REQUIRED=n", self.text)
        for name in ("breadboard1", "breadboard2", "pcb1"):
            self.assertNotIn("PRG32_START_BUTTON_REQUIRED",
                             (ROOT / f"profiles/sdkconfig.pins.{name}").read_text())

    def test_supplied_wiring(self):
        expected = {
            "LCD_SCLK": 4, "LCD_MOSI": 5, "LCD_CS": 6, "LCD_DC": 3, "LCD_RST": 2, "LCD_BL": 26,
            "JOYSTICK_X": 21, "JOYSTICK_Y": 22, "JOYSTICK_CLICK": 23,
            "BTN_A": 33, "BTN_B": 46, "BTN_C": 47, "BTN_D": 48,
        }
        for name, gpio in expected.items():
            self.assertIn(f"CONFIG_PRG32_PIN_{name}={gpio}\n", self.text)
        codec = {"I2C_SDA": 7, "I2C_SCL": 8, "MCLK": 13, "BCLK": 12, "WS": 10, "DOUT": 9, "PA": 53}
        for name, gpio in codec.items():
            self.assertIn(f"CONFIG_PRG32_AUDIO_ES8311_{name}_GPIO={gpio}\n", self.text)
        header = {"BCLK": 20, "LRCLK": 27, "DATA": 32}
        for name, gpio in header.items():
            self.assertIn(f"CONFIG_PRG32_AUDIO_I2S_{name}_GPIO={gpio}\n", self.text)

    def test_spi_clock_fits_the_crystal_source(self):
        clock = int(re.search(r"^CONFIG_PRG32_LCD_SPI_CLOCK_HZ=(\d+)", self.text, re.M).group(1))
        self.assertLessEqual(clock, 20_000_000)


class P4CliTests(unittest.TestCase):
    def test_device_commands_require_a_port(self):
        from prg32.prg32 import main
        for argv in (["esp32p4", "flash"], ["esp32p4", "run"], ["esp32p4", "key", "A"],
                     ["esp32p4", "save-list"], ["esp32p4", "upload", "x.prg32"]):
            with self.subTest(argv=argv), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                main(argv)

    def test_build_defaults_to_p4devkit1(self):
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.build_esp32p4") as build:
            main(["esp32p4", "build", "-s", "-k"])
        args = build.call_args[0][0]
        self.assertEqual(args.pin_profile, "p4devkit1")
        self.assertTrue(args.skip_target)
        self.assertTrue(args.no_erase_sdkconfig)


if __name__ == "__main__":
    unittest.main()
