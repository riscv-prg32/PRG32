"""The external UDA1334A I2S stereo DAC (docs/hardware/audio.md#uda1334a-stereo-dac).

The DAC is one more choice of the audio output device, on the I2S header pins
of any ESP32-C6 or ESP32-P4 pin profile that defines them, selected by the
profiles/sdkconfig.audio.uda1334 fragment (`--audio uda1334`). These tests
keep the Kconfig choice, the fragment, the build composition, and the driver's
order of operations (unmute after the clocks run, mute before they stop).
"""

import io
import re
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from types import SimpleNamespace

from prg32.utilities.audio_devices import (
    AUDIO_DEVICE_FRAGMENTS,
    audio_device_fragment,
    profile_i2s_pins,
)
from prg32.utilities.pin_profiles import resolve_pin_profile

ROOT = Path(__file__).resolve().parent.parent
AUDIO = ROOT / "components" / "prg32_audio"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


class KconfigTests(unittest.TestCase):
    def test_uda1334_is_an_output_device_on_every_target(self):
        text = read(AUDIO / "Kconfig")
        choice = text[text.index("choice PRG32_AUDIO_OUTPUT"):]
        choice = choice[:choice.index("endchoice")]
        entry = choice[choice.index("config PRG32_AUDIO_UDA1334"):]
        entry = entry[:entry.index("config PRG32_AUDIO_ES8311")]
        # Not limited to one chip, unlike the ES8311.
        self.assertNotIn("depends on", entry)
        # The default device of each target does not change.
        self.assertIn("default PRG32_AUDIO_ES8311 if IDF_TARGET_ESP32P4", choice)
        self.assertIn("default PRG32_AUDIO_MAX98357A", choice)

    def test_mute_gpio_defaults_to_not_wired(self):
        text = read(AUDIO / "Kconfig")
        entry = re.search(r"config PRG32_AUDIO_UDA1334_MUTE_GPIO\n(.*?)\n\n", text, re.S)
        self.assertIsNotNone(entry)
        self.assertIn("depends on PRG32_AUDIO_UDA1334", entry.group(1))
        self.assertIn("default -1", entry.group(1))


class FragmentTests(unittest.TestCase):
    def test_fragment_selects_the_dac_in_stereo(self):
        text = read(ROOT / "profiles" / "sdkconfig.audio.uda1334")
        self.assertIn("CONFIG_PRG32_AUDIO_UDA1334=y\n", text)
        self.assertIn("CONFIG_PRG32_AUDIO_MODE_STEREO=y\n", text)
        self.assertIn("CONFIG_PRG32_AUDIO_UDA1334_MUTE_GPIO=-1\n", text)
        # Pins stay in the pin profiles.
        self.assertNotIn("CONFIG_PRG32_AUDIO_I2S_", re.sub(r"#.*", "", text))

    def test_default_adds_nothing(self):
        self.assertIsNone(audio_device_fragment(None, None))
        self.assertIsNone(audio_device_fragment("default", resolve_pin_profile("pcb1")))

    def test_profiles_with_i2s_header_pins_accept_it(self):
        for profile in ("breadboard1", "breadboard2", "pcb1", "prg32-pad",
                        "p4devkit1_ili9341", "p4devkit1_lt8912b"):
            with self.subTest(profile=profile):
                path = resolve_pin_profile(profile)
                self.assertTrue(all(g >= 0 for g in profile_i2s_pins(path).values()))
                self.assertEqual(audio_device_fragment("uda1334", path),
                                 AUDIO_DEVICE_FRAGMENTS["uda1334"])

    def test_profile_without_i2s_header_pins_refuses_it(self):
        with self.assertRaises(ValueError):
            audio_device_fragment("uda1334", resolve_pin_profile("p4pc_olimex_hdmi"))

    def test_unknown_device_is_refused(self):
        with self.assertRaises(ValueError):
            audio_device_fragment("pcm5102", resolve_pin_profile("pcb1"))


class BuildCompositionTests(unittest.TestCase):
    def test_esp32c6_adds_the_fragment_after_the_pin_profile(self):
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        parts = get_esp32c6_sdkconfig_defaults(
            SimpleNamespace(pin_profile="pcb1", audio="uda1334", debug=False)).split(";")
        self.assertIn("profiles/sdkconfig.audio.uda1334", parts)
        self.assertEqual(parts.index("profiles/sdkconfig.audio.uda1334"),
                         parts.index("profiles/sdkconfig.pins.pcb1") + 1)

    def test_esp32c6_default_keeps_the_old_list(self):
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        defaults = get_esp32c6_sdkconfig_defaults(SimpleNamespace(pin_profile="pcb1", debug=False))
        self.assertNotIn("sdkconfig.audio.", defaults)

    def test_esp32p4_adds_the_fragment_after_the_pin_profile(self):
        from prg32.esp32p4.build_esp32p4 import esp32p4_sdkconfig_defaults
        parts = esp32p4_sdkconfig_defaults(
            SimpleNamespace(pin_profile="p4devkit1_ili9341", audio="uda1334", debug=False)).split(";")
        self.assertEqual(parts.index("profiles/sdkconfig.audio.uda1334"),
                         parts.index("profiles/sdkconfig.pins.p4devkit1_ili9341") + 1)

    def test_esp32p4_refuses_it_on_the_olimex_board(self):
        from prg32.esp32p4.build_esp32p4 import esp32p4_sdkconfig_defaults
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit):
                esp32p4_sdkconfig_defaults(
                    SimpleNamespace(pin_profile="p4pc_olimex_hdmi", audio="uda1334", debug=False))


class DriverTests(unittest.TestCase):
    def test_driver_is_built(self):
        self.assertIn('"audio_uda1334.c"', read(AUDIO / "CMakeLists.txt"))

    def test_rate_range_is_the_data_sheet_audio_mode(self):
        header = read(AUDIO / "audio_internal.h")
        self.assertIn("#define PRG32_AUDIO_UDA1334_MIN_RATE 16000u", header)
        self.assertIn("#define PRG32_AUDIO_UDA1334_MAX_RATE 50000u", header)

    def test_unmute_after_the_clocks_and_mute_before_they_stop(self):
        i2s = read(AUDIO / "audio_i2s.c")
        start = i2s[i2s.index("int prg32_audio_i2s_start("):i2s.index("void prg32_audio_i2s_stop(")]
        # The rate is checked before any pin is taken.
        self.assertLess(start.index("prg32_audio_uda1334_check_rate("),
                        start.index("gpio_config(&sd)"))
        self.assertLess(start.index("i2s_channel_enable(g_i2s_tx)"),
                        start.index("prg32_audio_uda1334_start("))
        stop = i2s[i2s.index("void prg32_audio_i2s_stop("):]
        self.assertLess(stop.index("prg32_audio_uda1334_stop()"),
                        stop.index("i2s_channel_disable(g_i2s_tx)"))

    def test_sd_pin_is_not_driven_for_the_dac(self):
        audio = read(AUDIO / "audio.c")
        branch = audio[audio.index("#elif CONFIG_PRG32_AUDIO_UDA1334"):]
        branch = branch[:branch.index("#else")]
        self.assertIn(".gpio_bclk = CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO,", branch)
        self.assertIn(".gpio_sd = -1,", branch)

    def test_mute_is_active_high(self):
        driver = read(AUDIO / "audio_uda1334.c")
        self.assertIn("muted ? 1 : 0", driver)


if __name__ == "__main__":
    unittest.main()
