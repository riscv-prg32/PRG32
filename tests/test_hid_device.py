"""One HID device for USB and Bluetooth LE (Phase E): prg32_hid_device.c and
the Bluetooth LE HID host's wiring.

tests/hid_device_test.c links the firmware's prg32_hid_device.c with the
keyboard, mouse, and game controller decoders and checks a report map read
into its parts and reports decoded both as USB sends them (report ID first)
and as Bluetooth LE sends them (ID apart, put back by
prg32_hid_device_ble_report). It runs with AddressSanitizer when the compiler
has it. The other tests read the sources: the USB and Bluetooth drivers share
that one decode path, Bluetooth is built on the ESP32-P4 only, every target
has the stubs, and no device address is reported. See
docs/hardware/ble_hid.md.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "components" / "prg32"
STUBS = ROOT / "tests" / "golden" / "stubs"
PROFILES = ROOT / "profiles"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


class HidDeviceHostTest(unittest.TestCase):
    def build(self, directory: Path, sanitize: bool) -> subprocess.CompletedProcess:
        command = [
            shutil.which("cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
            f"-I{COMPONENT / 'include'}", f"-I{COMPONENT}", f"-I{STUBS}",
            f"-I{ROOT / 'components' / 'prg32_audio' / 'include'}",
            str(ROOT / "tests" / "hid_device_test.c"),
            str(COMPONENT / "prg32_hid_device.c"),
            str(COMPONENT / "prg32_hid_keyboard.c"),
            str(COMPONENT / "prg32_hid_mouse.c"),
            str(COMPONENT / "prg32_hid_gamepad.c"),
            str(COMPONENT / "prg32_hid_descriptor.c"),
            str(COMPONENT / "prg32_input_common.c"),
            "-o", str(directory / "hid_device"),
        ]
        if sanitize:
            command[2:2] = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        return subprocess.run(command, capture_output=True, text=True)

    def test_device_on_host(self) -> None:
        if not shutil.which("cc"):
            self.skipTest("needs a C compiler")
        with tempfile.TemporaryDirectory() as name:
            directory = Path(name)
            result = self.build(directory, sanitize=True)
            if result.returncode != 0:
                result = self.build(directory, sanitize=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(directory / "hid_device")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class BleHidSourceTest(unittest.TestCase):
    BLE = COMPONENT / "prg32_ble_hid.c"
    FUNCTIONS = ("prg32_ble_hid_init", "prg32_ble_hid_pair", "prg32_ble_hid_forget",
                 "prg32_ble_hid_read", "prg32_ble_hid_mouse", "prg32_ble_hid_get_axes",
                 "prg32_ble_hid_status_json")

    def test_one_decode_path(self) -> None:
        for name in ("prg32_usb_hid.c", "prg32_ble_hid.c"):
            source = read(COMPONENT / name)
            self.assertIn("prg32_hid_device_decode(", source, name)
            self.assertIn("prg32_hid_device_buttons(", source, name)
            # No driver calls the part decoders on its own.
            for decoder in ("prg32_hid_gamepad_decode(", "prg32_hid_keyboard_decode(",
                            "prg32_hid_mouse_decode(", "prg32_hid_keyboard_typed("):
                self.assertNotIn(decoder, source, f"{name}: {decoder}")

    def test_every_target_has_the_functions(self) -> None:
        source = read(self.BLE)
        built, stubs = source.split("#else /* !CONFIG_PRG32_BLE_HID")
        header = read(COMPONENT / "include" / "prg32.h")
        for function in self.FUNCTIONS:
            self.assertIn(function + "(", header)
            for part, text in (("built", built), ("stubs", stubs)):
                self.assertRegex(text, rf"\n\w[\w \*]*\b{function}\(", f"{function} in {part}")
        self.assertIn('"prg32_ble_hid.c"', read(COMPONENT / "CMakeLists.txt"))
        self.assertIn('"prg32_hid_device.c"', read(COMPONENT / "CMakeLists.txt"))

    def test_ble_on_the_p4_only(self) -> None:
        kconfig = read(COMPONENT / "Kconfig")
        block = kconfig[kconfig.index("config PRG32_BLE_HID"):]
        block = block[:block.index("\nconfig ", 1)]
        self.assertIn("depends on IDF_TARGET_ESP32P4 && ESP_HOSTED_ENABLE_BT_NIMBLE", block)
        p4 = read(PROFILES / "sdkconfig.defaults.esp32p4")
        for line in ("CONFIG_BT_ENABLED=y", "CONFIG_BT_NIMBLE_ENABLED=y",
                     "CONFIG_BT_CONTROLLER_DISABLED=y", "CONFIG_BT_NIMBLE_TRANSPORT_UART=n",
                     "CONFIG_ESP_HOSTED_ENABLE_BT_NIMBLE=y", "CONFIG_BT_NIMBLE_HID_SERVICE=y",
                     "CONFIG_BT_NIMBLE_ROLE_CENTRAL=y", "CONFIG_BT_NIMBLE_NVS_PERSIST=y"):
            self.assertIn(line + "\n", p4)
        # The C6 keeps Bluetooth off (evidence/ble-c6-feasibility-2026-12-06/);
        # QEMU has no radio.
        for name in ("sdkconfig.defaults", "sdkconfig.defaults.esp32c6",
                     "sdkconfig.defaults.qemu", "sdkconfig.pins.pcb1",
                     "sdkconfig.pins.breadboard1", "sdkconfig.pins.breadboard2"):
            self.assertNotIn("CONFIG_BT_ENABLED=y", read(PROFILES / name), name)

    def test_no_device_address_reported(self) -> None:
        source = read(self.BLE)
        self.assertNotIn("ESP_BD_ADDR", source)
        self.assertNotIn("esp_hidh_dev_bda_get", source)
        self.assertNotRegex(source, r"%02x:%02x")
        status = source[source.index("char *prg32_ble_hid_status_json(void) {"):]
        self.assertNotIn("addr", status[:status.index("\n}\n")])

    def test_pairing_is_explicit(self) -> None:
        source = read(self.BLE)
        # Pairing only opens a discoverable HID advertiser, on request.
        self.assertIn("BLE_HS_ADV_F_DISC_LTD | BLE_HS_ADV_F_DISC_GEN", source)
        self.assertIn("UUID_HID_SERVICE 0x1812", source)
        self.assertIn("ble_hs_cfg.sm_bonding = 1;", source)
        # Reconnection opens bonded devices only.
        self.assertIn("ble_store_util_bonded_peers(", source)

    def test_http_endpoints(self) -> None:
        http = read(COMPONENT / "prg32_http_games.c")
        for method, path in (("GET", "/api/ble"), ("POST", "/api/ble/pair"),
                             ("POST", "/api/ble/forget")):
            self.assertIn(f'.uri = "{path}"', http)
            self.assertIn(f'\\"method\\":\\"{method}\\",\\"path\\":\\"{path}\\"', http)
        registered = len(re.findall(r"httpd_register_uri_handler\(", http))
        registered += len(re.findall(r"httpd_register_uri_handler\(",
                                     read(COMPONENT / "prg32_http_scores.c")))
        limit = int(re.search(r"cfg\.max_uri_handlers = (\d+);", http).group(1))
        self.assertLessEqual(registered, limit)


if __name__ == "__main__":
    unittest.main()
