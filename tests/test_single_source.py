"""One firmware source for every target (docs/software/platform_port.md).

The ESP32-C6 boards, the ESP32-P4 board, and both QEMU machines compile the
same source files from the same ESP-IDF project. Target differences live in
Kconfig, profiles/, the CMake component requirements, and the few files listed
in TARGET_FILES. These tests fail when a change adds a per-target source list
or spreads target checks into the shared code; such code belongs in
prg32_port.c/.h instead.
"""

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
FIRMWARE_DIRS = ("components/prg32", "components/prg32_audio", "main")

# Files allowed to test CONFIG_IDF_TARGET_* and why.
TARGET_FILES = {
    # The platform primitives: execution window and cache maintenance.
    "components/prg32/prg32_port.c",
    "components/prg32/prg32_port.h",
    # The device protocol transport: USB Serial/JTAG on ESP32-C6 boards,
    # UART0 on the ESP32-P4 and on QEMU.
    "components/prg32/prg32_usb_protocol.c",
    # The QEMU panel, whose framebuffer address differs per QEMU machine.
    "components/prg32/prg32_qemu_rgb_panel.c",
}

TARGET_MACRO = re.compile(r"\bCONFIG_IDF_TARGET_ESP32\w*")
TARGET_IF = re.compile(r"^\s*if\s*\((?:NOT\s+)?IDF_TARGET\b.*?^\s*endif\s*\(\s*\)", re.M | re.S)


def firmware_sources():
    for directory in FIRMWARE_DIRS:
        for path in sorted((ROOT / directory).rglob("*")):
            if path.suffix in (".c", ".h") and path.is_file():
                yield path


class SingleSourceTests(unittest.TestCase):
    def test_source_lists_do_not_depend_on_the_target(self):
        for directory in FIRMWARE_DIRS:
            cmake = (ROOT / directory / "CMakeLists.txt").read_text()
            cmake = re.sub(r"#.*", "", cmake)  # comments may name files
            for block in TARGET_IF.findall(cmake):
                self.assertNotRegex(block, r"\.(c|S)\b",
                                    f"{directory}/CMakeLists.txt picks source files by IDF_TARGET")
                self.assertNotIn("SRCS", block, f"{directory}/CMakeLists.txt")

    def test_target_checks_stay_in_the_platform_files(self):
        offenders = []
        for path in firmware_sources():
            relative = path.relative_to(ROOT).as_posix()
            if relative in TARGET_FILES:
                continue
            if TARGET_MACRO.search(path.read_text(errors="replace")):
                offenders.append(relative)
        self.assertEqual(offenders, [],
                         "target checks outside prg32_port and the transport; "
                         "move them to prg32_port.c/.h or add a reason to TARGET_FILES")

    def test_listed_target_files_exist(self):
        for relative in TARGET_FILES:
            self.assertTrue((ROOT / relative).is_file(), relative)

    def test_the_p4_build_uses_the_c6_wifi_code(self):
        # Wi-Fi on the P4 goes through esp_wifi_remote, which provides the
        # esp_wifi API, so prg32_wifi.c has no P4 branch.
        source = (ROOT / "components/prg32/prg32_wifi.c").read_text()
        self.assertNotIn("ESP32P4", source)
        self.assertNotIn("esp_hosted", source)


if __name__ == "__main__":
    unittest.main()
