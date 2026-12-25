"""The ESP32-P4 pin profile and CLI (Phase B bring-up, docs/usage/esp32p4.md).

A pin profile names GPIOs of one chip, so each build refuses the profiles of
the other chip; these tests keep that rule and the wiring the user supplied for
waveshare_none_esp32p4devkit_ili9341_es8311, formerly p4devkit1_ili9341
(docs/hardware/profiles/p4devkit1_ili9341.md).
"""

import io
import re
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from prg32.utilities.pin_profiles import (
    PIN_PROFILE_TARGETS,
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
        self.assertEqual(pin_profile_target("profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_ili9341_es8311"), "esp32p4")
        for name in ("breadboard1", "breadboard2", "pcb1"):
            self.assertEqual(pin_profile_target(name), "esp32c6")

    def test_hdmi_frames_go_on_while_flash_is_written(self):
        # The panel starts each frame from an interrupt, which must run, with
        # its callback in IRAM, while a download or a save writes flash.
        profile = (ROOT / "profiles" / "sdkconfig.defaults.esp32p4").read_text(encoding="utf-8")
        self.assertIn("\nCONFIG_LCD_DSI_ISR_CACHE_SAFE=y\n", profile)
        driver = (ROOT / "components" / "prg32" / "prg32_display_lt8912b.c").read_text(encoding="utf-8")
        self.assertIn("static IRAM_ATTR bool copy_done(", driver)

    def test_the_lt8912b_profile_is_an_esp32p4_profile(self):
        self.assertEqual(pin_profile_target("p4devkit1_lt8912b"), "esp32p4")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build"):
            check_pin_profile_target("p4devkit1_lt8912b", "esp32c6")

    def test_both_hdmi_profiles_send_1280x720(self):
        # A 16:9 TV stretched the 4:3 800x600 mode on both boards
        # (evidence/p4pc-hdmi-aspect-2026-12-15/checks.txt).
        for name in ("p4devkit1_lt8912b", "p4pc_olimex_hdmi"):
            text = resolve_pin_profile(name).read_text()
            self.assertIn("CONFIG_PRG32_LT8912B_MODE_1280X720=y\n", text, name)
            self.assertNotIn("CONFIG_PRG32_LT8912B_MODE_800X600=y", text, name)

    def test_the_old_names_still_work(self):
        # p4devkit1 was renamed p4devkit1_ili9341 on 2026-12-13, and both
        # became the ID waveshare_none_esp32p4devkit_ili9341_es8311 on 2026-12-17; the old names stay usable.
        for old in ("p4devkit1", " P4DEVKIT1 ", "p4devkit1_ili9341"):
            self.assertEqual(canonical_pin_profile(old), "waveshare_none_esp32p4devkit_ili9341_es8311")
        self.assertEqual(canonical_pin_profile("p4devkit1_lt8912b"), "waveshare_none_esp32p4devkit_lt8912b_es8311")
        self.assertEqual(canonical_pin_profile("p4pc_olimex_hdmi"), "olimex_none_esp32p4pc_lt8912b_es8311")
        self.assertEqual(pin_profile_target("p4devkit1"), "esp32p4")
        self.assertEqual(resolve_pin_profile("p4devkit1"),
                         ROOT / "profiles/sdkconfig.pins.waveshare_none_esp32p4devkit_ili9341_es8311")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build"):
            check_pin_profile_target("p4devkit1", "esp32c6")
        for old in ("p4devkit1", "p4devkit1_ili9341", "p4devkit1_lt8912b", "p4pc_olimex_hdmi"):
            self.assertFalse((ROOT / f"profiles/sdkconfig.pins.{old}").exists(), old)

    def test_cmake_maps_an_old_sdkconfig_to_the_new_profile(self):
        cmake = (ROOT / "CMakeLists.txt").read_text()
        self.assertIn("P4DEVKIT1|P4DEVKIT1_ILI9341|P4DEVKIT1_LT8912B|P4PC_OLIMEX_HDMI)=y$", cmake)
        self.assertIn('"p4devkit1=waveshare_none_esp32p4devkit_ili9341_es8311"', cmake)
        self.assertIn('"p4devkit1_lt8912b=waveshare_none_esp32p4devkit_lt8912b_es8311"', cmake)
        self.assertIn('"p4pc_olimex_hdmi=olimex_none_esp32p4pc_lt8912b_es8311"', cmake)
        # A P4 build accepts a profile whose board field is an ESP32-P4 board.
        self.assertIn('CONFIG_PRG32_DEFAULT_PIN_PROFILE MATCHES "^[a-z0-9]+_[a-z0-9]+_esp32p4', cmake)

    def test_each_p4_profile_has_its_name_in_kconfig(self):
        kconfig = (ROOT / "components/prg32/Kconfig").read_text()
        for name in PIN_PROFILE_TARGETS:
            symbol = "PRG32_PIN_PROFILE_" + name.upper()
            self.assertIn(f'default "{name}" if {symbol}', kconfig)
            pins = resolve_pin_profile(name).read_text()
            self.assertIn(f"CONFIG_{symbol}=y", pins)
            self.assertIn(f'CONFIG_PRG32_PIN_PROFILE_NAME="{name}"', pins)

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
        self.text = resolve_pin_profile("p4devkit1_ili9341").read_text()

    def test_kconfig_offers_the_profile_only_on_the_p4(self):
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_PIN_PROFILE_WAVESHARE_NONE_ESP32P4DEVKIT_ILI9341_ES8311")
        self.assertIn("depends on IDF_TARGET_ESP32P4", entry)
        self.assertIn("depends on IDF_TARGET_ESP32P4",
                      kconfig_entry("components/prg32_audio/Kconfig", "PRG32_AUDIO_ES8311"))

    def test_start_stays_required_on_every_other_profile(self):
        self.assertIn("default y", kconfig_entry("components/prg32/Kconfig", "PRG32_START_BUTTON_REQUIRED"))
        self.assertIn("CONFIG_PRG32_START_BUTTON_REQUIRED=n", self.text)
        for name in ("breadboard1", "breadboard2", "pcb1"):
            self.assertNotIn("PRG32_START_BUTTON_REQUIRED",
                             resolve_pin_profile(name).read_text())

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

    def test_build_defaults_to_the_devkit_ili9341_profile(self):
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.build_esp32p4") as build:
            main(["esp32p4", "build", "-s", "-k"])
        args = build.call_args[0][0]
        self.assertEqual(args.pin_profile, "waveshare_none_esp32p4devkit_ili9341_es8311")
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
        pins = resolve_pin_profile("p4devkit1_ili9341").read_text()
        used = {int(value) for value in re.findall(r"^CONFIG_PRG32_\w*(?:PIN|GPIO)\w*=(\d+)$", pins, re.M)}
        self.assertFalse(used & self.HOSTED_GPIOS, sorted(used & self.HOSTED_GPIOS))


class OlimexP4PcProfileTests(unittest.TestCase):
    """olimex_none_esp32p4pc_lt8912b_es8311 (formerly p4pc_olimex_hdmi): the Olimex ESP32-P4-PC, pins from its Rev.C schematic
    (docs/hardware/profiles/p4pc_olimex_hdmi.md)."""

    def setUp(self):
        self.text = resolve_pin_profile("p4pc_olimex_hdmi").read_text()

    def test_it_is_an_esp32p4_profile(self):
        self.assertEqual(pin_profile_target("p4pc_olimex_hdmi"), "esp32p4")
        with self.assertRaisesRegex(ValueError, "prg32 esp32p4 build -p p4pc_olimex_hdmi"):
            check_pin_profile_target("p4pc_olimex_hdmi", "esp32c6")
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_PIN_PROFILE_OLIMEX_NONE_ESP32P4PC_LT8912B_ES8311")
        self.assertIn("depends on IDF_TARGET_ESP32P4", entry)

    def test_schematic_wiring(self):
        expected = {
            "PRG32_PIN_LT8912B_I2C_SDA": 7, "PRG32_PIN_LT8912B_I2C_SCL": 8,
            "PRG32_AUDIO_ES8311_I2C_SDA_GPIO": 7, "PRG32_AUDIO_ES8311_I2C_SCL_GPIO": 8,
            "PRG32_AUDIO_ES8311_MCLK_GPIO": 13, "PRG32_AUDIO_ES8311_BCLK_GPIO": 12,
            "PRG32_AUDIO_ES8311_WS_GPIO": 10, "PRG32_AUDIO_ES8311_DOUT_GPIO": 9,
            "PRG32_AUDIO_ES8311_PA_GPIO": -1,
            "PRG32_ETHERNET_MDC_GPIO": 31, "PRG32_ETHERNET_MDIO_GPIO": 52,
            "PRG32_ETHERNET_PHY_RST_GPIO": 51, "PRG32_ETHERNET_PHY_ADDR": 1,
            "PRG32_SD_CLK_GPIO": 43, "PRG32_SD_CMD_GPIO": 44,
            "PRG32_SD_D0_GPIO": 39, "PRG32_SD_D1_GPIO": 40,
            "PRG32_SD_D2_GPIO": 41, "PRG32_SD_D3_GPIO": 42,
            "PRG32_SD_LDO_CHANNEL": 4, "PRG32_SD_POWER_GPIO": 45, "PRG32_SD_POWER_ON_LEVEL": 0,
        }
        for name, value in expected.items():
            self.assertIn(f"CONFIG_{name}={value}\n", self.text)
        self.assertIn("CONFIG_PRG32_DISPLAY_LT8912B=y", self.text)
        self.assertIn("CONFIG_PRG32_JOYSTICK_NONE=y", self.text)
        self.assertIn("CONFIG_PRG32_START_BUTTON_REQUIRED=n", self.text)

    def test_the_protocol_runs_on_the_usb_c_port(self):
        # The board's USB-C connector is the chip's USB Serial/JTAG port.
        self.assertIn("CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG=y", self.text)
        self.assertIn("CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y", self.text)
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_PROTOCOL_USB_SERIAL_JTAG")
        self.assertIn("!PRG32_DISPLAY_QEMU_RGB", entry)
        self.assertIn("default y if IDF_TARGET_ESP32C6", entry)
        source = (ROOT / "components/prg32/prg32_usb_protocol.c").read_text()
        self.assertIn("#if CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG", source)
        cmake = (ROOT / "components/prg32/CMakeLists.txt").read_text()
        p4_block = cmake.split('if(IDF_TARGET STREQUAL "esp32p4")', 1)[1].split("endif()", 1)[0]
        self.assertIn("esp_driver_usb_serial_jtag", p4_block)

    def test_the_usb_host_runs_at_full_speed_behind_the_onboard_hub(self):
        # All USB-A sockets sit behind a high-speed hub; ESP-IDF has no
        # transaction translator on the P4 (docs/hardware/usb_gamepad.md#limits).
        self.assertIn("CONFIG_USB_HOST_HUBS_SUPPORTED=y", self.text)
        self.assertIn("CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY=y", self.text)
        # A full-speed receiver behind the hub needs more time than ESP-IDF's
        # defaults (evidence/p4pc-olimex-hdmi-2026-12-14/checks.txt).
        self.assertIn("CONFIG_USB_HOST_EXT_PORT_RESET_RECOVERY_DELAY_MS=100", self.text)
        self.assertIn("CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_ENABLE=y", self.text)
        self.assertIn("CONFIG_USB_HOST_EXT_PORT_CUSTOM_POWER_ON_DELAY_MS=500", self.text)
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_USB_HOST_FULL_SPEED_ONLY")
        self.assertIn("depends on PRG32_USB_HID", entry)
        self.assertIn("default n", entry)
        source = (ROOT / "components/prg32/prg32_usb_hid.c").read_text()
        self.assertIn("usb_dwc_ll_hcfg_set_fsls_supp_only(&USB_DWC_HS)", source)
        self.assertIn("usb_host_lib_set_root_port_power(true)", source)
        for name in ("p4devkit1_ili9341", "p4devkit1_lt8912b"):
            pins = resolve_pin_profile(name).read_text()
            self.assertNotIn("PRG32_USB_HOST_FULL_SPEED_ONLY", pins)

    def test_the_full_speed_port_is_an_option_off_by_default(self):
        # The second USB-OTG controller (PHY on GPIO26/27), header EXT1 on this board.
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_USB_HOST_FULL_SPEED_PORT")
        self.assertIn("depends on PRG32_USB_HID", entry)
        self.assertIn("default n", entry)
        self.assertIn("!PRG32_USB_HOST_FULL_SPEED_PORT",
                      kconfig_entry("components/prg32/Kconfig", "PRG32_USB_HOST_FULL_SPEED_ONLY"))
        self.assertNotIn("PRG32_USB_HOST_FULL_SPEED_PORT", self.text)
        source = (ROOT / "components/prg32/prg32_usb_hid.c").read_text()
        self.assertIn(".peripheral_map = USB_HOST_FULL_SPEED_PORT ? (1u << 1) : 0u", source)
        # An off Kconfig bool defines no macro: the C code reads 0/1 macros.
        self.assertNotIn("CONFIG_PRG32_USB_HOST_FULL_SPEED_PORT ?", source)
        self.assertNotIn("CONFIG_PRG32_USB_HOST_FULL_SPEED_ONLY ?", source)

    def test_the_dev_kit_profiles_keep_the_protocol_on_uart0(self):
        for name in ("p4devkit1_ili9341", "p4devkit1_lt8912b"):
            pins = resolve_pin_profile(name).read_text()
            self.assertNotIn("PRG32_PROTOCOL_USB_SERIAL_JTAG", pins)


def partition_rows(path):
    """(name, type, subtype, offset, size) of every row of a partition table."""
    from prg32.utilities.partition_handler import parse_partition_size
    rows = []
    for raw in (ROOT / path).read_text().splitlines():
        line = raw.split("#", 1)[0].strip()
        if line:
            name, kind, subtype, offset, size = [c.strip() for c in line.split(",")[:5]]
            rows.append((name, kind, subtype, parse_partition_size(offset), parse_partition_size(size)))
    return rows


class P4CartridgeSlotTests(unittest.TestCase):
    """32 cartridge slots on the ESP32-P4 (docs/software/cartridges.md#cartridge-slots)."""

    C6_TABLE = "profiles/partitions_prg32.csv"
    P4_TABLE = "profiles/partitions_prg32_p4.csv"

    def test_the_p4_table_keeps_the_c6_layout_and_adds_cart8_to_cart31(self):
        c6 = partition_rows(self.C6_TABLE)
        p4 = partition_rows(self.P4_TABLE)
        self.assertEqual(p4[:len(c6)], c6)
        extra = p4[len(c6):]
        self.assertEqual([row[0] for row in extra], [f"cart{n}" for n in range(8, 32)])
        self.assertTrue(all(row[1] == "data" and row[4] == 128 * 1024 for row in extra))

    def test_the_p4_table_fits_16_mb_without_overlaps(self):
        rows = sorted(partition_rows(self.P4_TABLE), key=lambda row: row[3])
        for before, after in zip(rows, rows[1:]):
            self.assertLessEqual(before[3] + before[4], after[3], (before[0], after[0]))
        self.assertLessEqual(rows[-1][3] + rows[-1][4], 16 * 1024 * 1024)

    def test_slot_subtypes_match_the_firmware_table_and_avoid_the_saves(self):
        rows = {row[0]: int(row[2], 16) for row in partition_rows(self.P4_TABLE) if row[2].startswith("0x")}
        storage = (ROOT / "components/prg32/prg32_storage.c").read_text()
        table = re.search(r"g_partition_subtypes\[PRG32_CART_SLOT_COUNT_MAX\] = \{(.*?)\};", storage, re.S).group(1)
        firmware = [int(value, 16) for value in re.findall(r"0x[0-9a-fA-F]+", table)]
        self.assertEqual(firmware, [rows[f"cart{n}"] for n in range(32)])
        self.assertNotIn(rows["saves"], firmware)

    def test_only_the_p4_defaults_select_32_slots(self):
        entry = kconfig_entry("components/prg32/Kconfig", "PRG32_CART_SLOT_COUNT")
        self.assertIn("default 32 if IDF_TARGET_ESP32P4", entry)
        self.assertIn("default 8", entry)
        p4 = (ROOT / "profiles/sdkconfig.defaults.esp32p4").read_text()
        self.assertIn('CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="profiles/partitions_prg32_p4.csv"', p4)
        self.assertIn("CONFIG_PRG32_CART_SLOT_COUNT=32", p4)
        for other in ("profiles/sdkconfig.defaults", "profiles/sdkconfig.defaults.qemu",
                      "profiles/sdkconfig.defaults.esp32c6"):
            path = ROOT / other
            if path.exists():
                self.assertNotIn("partitions_prg32_p4.csv", path.read_text(), other)
                self.assertNotIn("CONFIG_PRG32_CART_SLOT_COUNT", path.read_text(), other)

    def test_the_header_falls_back_to_eight_slots(self):
        header = (ROOT / "components/prg32/include/prg32.h").read_text()
        self.assertIn("#define CONFIG_PRG32_CART_SLOT_COUNT 8", header)
        self.assertIn("#define PRG32_CART_SLOT_COUNT_MAX 32", header)

    def test_the_protocol_accepts_two_digit_slot_names(self):
        source = (ROOT / "components/prg32/prg32_usb_protocol.c").read_text()
        body = re.search(r"static int slot_from_name\(const char \*name\) \{(.*?)\n\}", source, re.S).group(1)
        self.assertIn("length > 2", body)
        self.assertIn("slot < PRG32_CART_SLOT_COUNT", body)

    def test_p4_uploads_check_slots_against_the_p4_table(self):
        from prg32.prg32 import main
        from prg32.utilities.partition_handler import read_partition_slot
        with mock.patch("prg32.prg32.upload_esp32c6") as upload:
            main(["esp32p4", "upload", "x.prg32", "--port", "/dev/null", "--slot", "cart31"])
        args = upload.call_args[0][0]
        self.assertTrue(args.partitions.endswith("partitions_prg32_p4.csv"))
        self.assertEqual(read_partition_slot(Path(args.partitions), "cart31"), (0x690000, 128 * 1024))
