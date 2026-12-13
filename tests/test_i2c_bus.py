"""One shared I2C bus for the ES8311 codec and the LT8912B bridge.

ESP-IDF's legacy I2C driver can be installed once per port; a second
i2c_driver_install() returns ESP_FAIL. On 2026-12-13 the p4devkit1_lt8912b
firmware lost its audio that way on a DEV-KIT: the bridge installed I2C port 0
first and the codec's own install failed ("i2c driver install error", no
"ES8311 ready"). These checks keep every install in prg32_i2c_bus.c and both
drivers on it (docs/hardware/lt8912b_hdmi.md).
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE_DIRS = ("components/prg32", "components/prg32_audio", "main")
BUS = "components/prg32_audio/prg32_i2c_bus.c"


def source(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def code_only(text: str) -> str:
    """Drop C comments so names in them do not count."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


class SharedI2cBusTests(unittest.TestCase):
    def test_only_the_bus_helper_installs_the_legacy_driver(self) -> None:
        offenders = []
        for directory in FIRMWARE_DIRS:
            for path in sorted((ROOT / directory).rglob("*.c")):
                relative = path.relative_to(ROOT).as_posix()
                if relative == BUS:
                    continue
                code = code_only(path.read_text(encoding="utf-8", errors="replace"))
                if re.search(r"\bi2c_(driver_install|param_config)\s*\(", code):
                    offenders.append(relative)
        self.assertEqual(offenders, [])

    def test_both_drivers_share_the_bus(self) -> None:
        for path in ("components/prg32_audio/audio_es8311.c",
                     "components/prg32/prg32_display_lt8912b.c"):
            code = code_only(source(path))
            self.assertIn('#include "prg32_i2c_bus.h"', source(path), path)
            self.assertRegex(code, r"\bprg32_i2c_bus_acquire\s*\(", path)
            # The old check for ESP_ERR_INVALID_STATE never matched: the
            # legacy driver answers ESP_FAIL to a second install.
            self.assertNotIn("ESP_ERR_INVALID_STATE", code, path)

    def test_the_helper_installs_once_and_shares_same_pins_only(self) -> None:
        code = code_only(source(BUS))
        self.assertIn("xSemaphoreCreateMutexStatic", code)
        self.assertRegex(code, r"if \(bus->installed\)")
        self.assertRegex(code, r"bus->sda_gpio == sda_gpio && bus->scl_gpio == scl_gpio")
        self.assertIn("ESP_ERR_INVALID_STATE", code)
        self.assertEqual(code.count("i2c_driver_install("), 1)
        self.assertIn('"prg32_i2c_bus.c"', source("components/prg32_audio/CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
