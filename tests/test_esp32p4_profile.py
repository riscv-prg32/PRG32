"""The ESP32-P4 pin profile and CLI (Phase B bring-up, docs/usage/esp32p4.md).

A pin profile names GPIOs of one chip, so each build refuses the profiles of
the other chip; these tests keep that rule and the p4devkit1_ili9341 wiring the user
supplied (docs/hardware/profiles/p4devkit1_ili9341.md).
"""

import io
import re
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from prg32.utilities.pin_profiles import (
    canonical_pin_profile,
    check_pin_profile_target,
    pin_profile_target,
    resolve_pin_profile,
)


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
        self.assertEqual(pin_profile_target("p4devkit1_ili9341"), "esp32p4")
        self.assertEqual(pin_profile_target("profiles/sdkconfig.pins.p4devkit1_ili9341"), "esp32p4")
        for name in ("breadboard1", "breadboard2", "pcb1"):
            self.assertEqual(pin_profile_target(name), "esp32c6")

    def test_the_lt8912b_profile_is_an_esp32p4_profile(self):
        self.assertEqual(pin_profile_target("p4devkit1_lt8912b"), "esp32p4")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build"):
            check_pin_profile_target("p4devkit1_lt8912b", "esp32c6")

    def test_the_old_name_p4devkit1_still_works(self):
        # Renamed p4devkit1_ili9341 on 2026-12-13; the old name stays usable.
        self.assertEqual(canonical_pin_profile("p4devkit1"), "p4devkit1_ili9341")
        self.assertEqual(canonical_pin_profile(" P4DEVKIT1 "), "p4devkit1_ili9341")
        self.assertEqual(pin_profile_target("p4devkit1"), "esp32p4")
        self.assertEqual(resolve_pin_profile("p4devkit1"),
                         ROOT / "profiles/sdkconfig.pins.p4devkit1_ili9341")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build"):
            check_pin_profile_target("p4devkit1", "esp32c6")
        self.assertFalse((ROOT / "profiles/sdkconfig.pins.p4devkit1").exists())

    def test_cmake_maps_an_old_sdkconfig_to_the_new_profile(self):
        cmake = (ROOT / "CMakeLists.txt").read_text()
        self.assertIn('"CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1=y"', cmake)
        self.assertIn('if(PRG32_AUTOPROFILE STREQUAL "p4devkit1")', cmake)
        self.assertIn('"CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1_LT8912B=y"', cmake)

    def test_each_p4_profile_has_its_name_in_kconfig(self):
        kconfig = (ROOT / "components/prg32/Kconfig").read_text()
        for name in ("p4devkit1_ili9341", "p4devkit1_lt8912b"):
            symbol = "PRG32_PIN_PROFILE_" + name.upper()
            self.assertIn(f'default "{name}" if {symbol}', kconfig)
            pins = (ROOT / f"profiles/sdkconfig.pins.{name}").read_text()
            self.assertIn(f"CONFIG_{symbol}=y", pins)
            self.assertIn(f'CONFIG_PRG32_PIN_PROFILE_NAME="{name}"', pins)
            self.assertTrue((ROOT / f"docs/hardware/profiles/{name}.md").is_file())

    def test_a_build_refuses_the_other_chips_profile(self):
        check_pin_profile_target("p4devkit1_ili9341", "esp32p4")
        check_pin_profile_target("pcb1", "esp32c6")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build -p p4devkit1_ili9341"):
            check_pin_profile_target("p4devkit1_ili9341", "esp32c6")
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
        self.text = (ROOT / "profiles/sdkconfig.pins.p4devkit1_ili9341").read_text()

    def test_kconfig_offers_the_profile_only_on_the_p4(self):
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_PIN_PROFILE_P4DEVKIT1_ILI9341")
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
            "LCD_SCLK": 4, "LCD_MOSI": 5, "LCD_CS": 6, "LCD_DC": 3, "LCD_RST": 2, "LCD_BL": 1,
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

    def test_spi_clock_matches_the_c6_profiles(self):
        # 27 MHz needs the PLL clock source that prg32_port.h picks for the P4
        # (the 40 MHz crystal stops at 20 MHz, and the panel flickered).
        clock = int(re.search(r"^CONFIG_PRG32_LCD_SPI_CLOCK_HZ=(\d+)", self.text, re.M).group(1))
        self.assertEqual(clock, 27_000_000)
        port = (ROOT / "components/prg32/prg32_port.h").read_text()
        self.assertIn("#define PRG32_PORT_LCD_SPI_CLK_SRC SPI_CLK_SRC_SPLL", port)


class P4CliTests(unittest.TestCase):
    def test_device_commands_require_a_port(self):
        from prg32.prg32 import main
        for argv in (["esp32p4", "flash"], ["esp32p4", "run"], ["esp32p4", "key", "A"],
                     ["esp32p4", "save-list"], ["esp32p4", "upload", "x.prg32"]):
            with self.subTest(argv=argv), redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                main(argv)

    def test_build_defaults_to_p4devkit1_ili9341(self):
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.build_esp32p4") as build:
            main(["esp32p4", "build", "-s", "-k"])
        args = build.call_args[0][0]
        self.assertEqual(args.pin_profile, "p4devkit1_ili9341")
        self.assertTrue(args.skip_target)
        self.assertTrue(args.no_erase_sdkconfig)


if __name__ == "__main__":
    unittest.main()


class HostedWifiTests(unittest.TestCase):
    """Wi-Fi on the P4 goes through the DEV-KIT's ESP32-C6 companion chip
    (ESP-Hosted over SDIO, docs/usage/esp32p4.md#wi-fi-through-the-esp32-c6)."""

    # esp_hosted's ESP32-P4 defaults, which the board ran with: SDIO slot 1,
    # CLK 18, CMD 19, D0-D3 14-17, companion reset on GPIO 54.
    HOSTED_GPIOS = {14, 15, 16, 17, 18, 19, 54}

    def test_the_p4_is_not_excluded_from_wifi(self):
        config = (ROOT / "main/prg32_config.h").read_text()
        gate = re.search(r"^#if (.*)\n#define PRG32_WIFI_ENABLE 0$", config, re.M)
        self.assertIsNotNone(gate)
        self.assertNotIn("ESP32P4", gate.group(1))

    def test_hosted_components_only_for_the_p4(self):
        manifest = (ROOT / "components/prg32/idf_component.yml").read_text()
        for name in ("espressif/esp_wifi_remote", "espressif/esp_hosted"):
            entry = re.search(rf"^  {re.escape(name)}:\n((?:    .*\n|      .*\n)+)", manifest, re.M)
            self.assertIsNotNone(entry, name)
            self.assertIn('if: "target == esp32p4"', entry.group(1))
            self.assertIn("require: no", entry.group(1))

    def test_p4_defaults_keep_the_network_services(self):
        defaults = (ROOT / "profiles/sdkconfig.defaults.esp32p4").read_text()
        self.assertNotIn("# CONFIG_PRG32_GAME_UPLOAD_ENABLE is not set", defaults)
        self.assertNotIn("CONFIG_PRG32_MULTIPLAYER_OFFLINE_STUB=y", defaults)
        self.assertIn("CONFIG_ESP_HOSTED_CP_TARGET_ESP32C6=y", defaults)
        # 20 buffers per queue (the esp_hosted default) boot-looped the board.
        for queue in ("TX", "RX"):
            size = re.search(rf"^CONFIG_ESP_HOSTED_SDIO_{queue}_Q_SIZE=(\d+)$", defaults, re.M)
            self.assertIsNotNone(size, queue)
            self.assertLessEqual(int(size.group(1)), 5)

    def test_profile_leaves_the_companion_pins_free(self):
        pins = (ROOT / "profiles/sdkconfig.pins.p4devkit1_ili9341").read_text()
        used = {int(value) for value in re.findall(r"^CONFIG_PRG32_\w*(?:PIN|GPIO)\w*=(\d+)$", pins, re.M)}
        self.assertFalse(used & self.HOSTED_GPIOS, sorted(used & self.HOSTED_GPIOS))
