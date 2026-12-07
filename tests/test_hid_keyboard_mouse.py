"""Check the USB HID keyboard and mouse mapping on a computer.

tests/hid_keyboard_mouse_test.c links the firmware's own prg32_hid_keyboard.c,
prg32_hid_mouse.c, prg32_hid_gamepad.c, and prg32_hid_descriptor.c (what
prg32_usb_hid.c uses on the ESP32-P4) and prg32_input_common.c. It runs with
AddressSanitizer when the compiler has it, so a descriptor or report read past
its end fails the test. Skipped when no C compiler is available. The keyboard
table must stay the QEMU keyboard mapper's. See
docs/hardware/usb_keyboard_mouse.md.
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


class HidKeyboardMouseHostTest(unittest.TestCase):
    def build(self, directory: Path, sanitize: bool) -> subprocess.CompletedProcess:
        command = [
            shutil.which("cc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-g",
            f"-I{COMPONENT / 'include'}", f"-I{COMPONENT}", f"-I{STUBS}",
            f"-I{ROOT / 'components' / 'prg32_audio' / 'include'}",
            str(ROOT / "tests" / "hid_keyboard_mouse_test.c"),
            str(COMPONENT / "prg32_hid_keyboard.c"),
            str(COMPONENT / "prg32_hid_mouse.c"),
            str(COMPONENT / "prg32_hid_gamepad.c"),
            str(COMPONENT / "prg32_hid_descriptor.c"),
            str(COMPONENT / "prg32_input_common.c"),
            "-o", str(directory / "hid_keyboard_mouse"),
        ]
        if sanitize:
            command[2:2] = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        return subprocess.run(command, capture_output=True, text=True)

    def test_mapping_on_host(self) -> None:
        if not shutil.which("cc"):
            self.skipTest("needs a C compiler")
        with tempfile.TemporaryDirectory() as name:
            directory = Path(name)
            result = self.build(directory, sanitize=True)
            if result.returncode != 0:
                result = self.build(directory, sanitize=False)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(directory / "hid_keyboard_mouse")],
                                 capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class HidKeyboardMouseSourceTest(unittest.TestCase):
    """The USB keyboard keys are the QEMU keyboard mapper's keys."""

    # HID Keyboard page usages of the letters and named keys.
    USAGES = {
        **{chr(ord("a") + i): 0x04 + i for i in range(26)},
        "enter": 0x28, "esc": 0x29, "backspace": 0x2A, "space": 0x2C,
    }
    # The QEMU mapper's characters (prg32_qemu_input.c) and the named keys
    # documented for it in docs/usage/qemu.md.
    QEMU_NAMES = {"\\r": "enter", "\\n": "enter", " ": "space", "\\b": "backspace",
                  "0x7f": "backspace", "0x1b": "esc"}

    def qemu_keys(self) -> dict[int, str]:
        source = (COMPONENT / "prg32_qemu_input.c").read_text(encoding="utf-8")
        # The second switch: the first one reads arrow-key escape sequences.
        body = source[source.rindex("switch (byte)"):]
        keys: dict[int, str] = {}
        pending: list[str] = []
        for line in body.splitlines():
            for case in re.findall(r"case\s+('(?:\\.|.)'|0x[0-9a-fA-F]+):", line):
                text = case.strip("'")
                pending.append(text)
            press = re.search(r"qemu_press\(PRG32_BTN_(\w+)", line)
            if press:
                for text in pending:
                    name = self.QEMU_NAMES.get(text, text.lower())
                    if name in self.USAGES:
                        keys[self.USAGES[name]] = press.group(1)
                pending = []
            if "break;" in line and not press:
                pending = []
        return keys

    def usb_keys(self) -> dict[int, str]:
        source = (COMPONENT / "prg32_hid_keyboard.c").read_text(encoding="utf-8")
        table = source[source.index("KEYBOARD_KEYS[PRG32_HID_KEYBOARD_KEYS]"):]
        table = table[:table.index("};")]
        return {int(usage, 16): bit for usage, bit in
                re.findall(r"\{0x([0-9A-Fa-f]+), PRG32_BTN_(\w+)\}", table)}

    def test_usb_letters_match_qemu(self) -> None:
        qemu = self.qemu_keys()
        usb = self.usb_keys()
        self.assertGreaterEqual(len(qemu), 15)
        for usage, bit in qemu.items():
            self.assertIn(usage, usb, f"QEMU key 0x{usage:02x} missing from KEYBOARD_KEYS")
            # SELECT and START are one button.
            self.assertEqual(usb[usage].replace("START", "SELECT"),
                             bit.replace("START", "SELECT"))

    def test_arrows_are_mapped(self) -> None:
        usb = self.usb_keys()
        self.assertEqual(usb[0x52], "UP")
        self.assertEqual(usb[0x51], "DOWN")
        self.assertEqual(usb[0x50], "LEFT")
        self.assertEqual(usb[0x4F], "RIGHT")

    def test_firmware_reads_keyboards_and_mice(self) -> None:
        source = (COMPONENT / "prg32_usb_hid.c").read_text(encoding="utf-8")
        # One parse for all parts (prg32_hid_device.c, tests/test_hid_device.py).
        self.assertIn("prg32_hid_device_parse(desc, desc_len, &slot->parts);", source)
        device = (COMPONENT / "prg32_hid_device.c").read_text(encoding="utf-8")
        self.assertIn("prg32_hid_keyboard_parse(desc, len, &layout->keyboard)", device)
        self.assertIn("prg32_hid_mouse_parse(desc, len, &layout->mouse)", device)
        self.assertIn("HID_REPORT_PROTOCOL_BOOT", source)
        self.assertIn("prg32_hid_mouse_axes(&slot->device.mouse", source)
        cmake = (COMPONENT / "CMakeLists.txt").read_text(encoding="utf-8")
        for name in ("prg32_hid_descriptor.c", "prg32_hid_keyboard.c", "prg32_hid_mouse.c",
                     "prg32_hid_device.c"):
            self.assertIn(f'"{name}"', cmake)



class ReadKeyTest(unittest.TestCase):
    """prg32_read_key (ABI 1.16): typed characters from every keyboard source."""

    def test_abi_entry_and_feature(self) -> None:
        import json
        abi = json.loads((ROOT / "prg32" / "abi" / "prg32_abi.json").read_text(encoding="utf-8"))
        entry = next(fn for fn in abi["functions"] if fn["name"] == "prg32_read_key")
        self.assertEqual((entry["return"], entry["args"], entry["feature"]),
                         ("uint16_t", [], "read_key"))
        header = (COMPONENT / "include" / "prg32.h").read_text(encoding="utf-8")
        self.assertIn("uint16_t prg32_read_key(void);", header)
        abi_h = (COMPONENT / "include" / "prg32_abi.h").read_text(encoding="utf-8")
        self.assertIn("#define PRG32_FEATURE_READ_KEY (1u << 19)", abi_h)
        table = (COMPONENT / "prg32_abi_table.c").read_text(encoding="utf-8")
        self.assertIn("PRG32_FEATURE_READ_KEY", table)

    def test_sources_push_keys(self) -> None:
        usb = (COMPONENT / "prg32_usb_hid.c").read_text(encoding="utf-8")
        device = (COMPONENT / "prg32_hid_device.c").read_text(encoding="utf-8")
        self.assertIn("prg32_hid_keyboard_typed(&layout->keyboard", device)
        # USB and Bluetooth LE push what the shared decode typed.
        ble = (COMPONENT / "prg32_ble_hid.c").read_text(encoding="utf-8")
        for source in (usb, ble):
            self.assertIn("prg32_key_push(typed[i]);", source)
        qemu = (COMPONENT / "prg32_qemu_input.c").read_text(encoding="utf-8")
        self.assertIn("qemu_type(byte);", qemu)
        self.assertEqual(qemu.count("prg32_key_push(PRG32_KEY_ESCAPE);"), 2)

    def test_cartridge_load_clears_keys(self) -> None:
        cart = (COMPONENT / "prg32_cart.c").read_text(encoding="utf-8")
        load = cart[cart.index("prg32_multiplayer_leave();"):]
        self.assertLess(load.index("prg32_key_clear();"), load.index("prg32_audio_clear_assets();"))


class ReadMouseTest(unittest.TestCase):
    """prg32_read_mouse (ABI 1.16): movement and buttons of USB mice."""

    def test_abi_entry_and_feature(self) -> None:
        import json
        abi = json.loads((ROOT / "prg32" / "abi" / "prg32_abi.json").read_text(encoding="utf-8"))
        names = [fn["name"] for fn in abi["functions"]]
        self.assertEqual(names.index("prg32_read_mouse"), names.index("prg32_read_key") + 1)
        entry = abi["functions"][names.index("prg32_read_mouse")]
        self.assertEqual((entry["return"], entry["args"], entry["feature"]),
                         ("int", ["prg32_mouse_t *"], "read_mouse"))
        header = (COMPONENT / "include" / "prg32.h").read_text(encoding="utf-8")
        self.assertIn("int prg32_read_mouse(prg32_mouse_t *mouse);", header)
        abi_h = (COMPONENT / "include" / "prg32_abi.h").read_text(encoding="utf-8")
        self.assertIn("#define PRG32_FEATURE_READ_MOUSE (1u << 20)", abi_h)
        table = (COMPONENT / "prg32_abi_table.c").read_text(encoding="utf-8")
        self.assertIn("PRG32_FEATURE_READ_MOUSE", table)

    def test_usb_host_feeds_movement(self) -> None:
        usb = (COMPONENT / "prg32_usb_hid.c").read_text(encoding="utf-8")
        ble = (COMPONENT / "prg32_ble_hid.c").read_text(encoding="utf-8")
        for source in (usb, ble):
            self.assertRegex(source, r"prg32_mouse_move\(state\.mouse\.report_dx, "
                                     r"state\.mouse\.report_dy,\s+state\.mouse\.report_wheel\);")
        # Both builds define the presence reader: the P4 one and the stub.
        self.assertEqual(usb.count("int prg32_usb_hid_mouse(uint8_t *buttons) {"), 2)

    def test_cartridge_load_clears_movement(self) -> None:
        cart = (COMPONENT / "prg32_cart.c").read_text(encoding="utf-8")
        load = cart[cart.index("prg32_multiplayer_leave();"):]
        self.assertLess(load.index("prg32_mouse_clear();"),
                        load.index("prg32_audio_clear_assets();"))


if __name__ == "__main__":
    unittest.main()
