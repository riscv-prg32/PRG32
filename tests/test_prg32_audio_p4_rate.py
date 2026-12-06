"""48 kHz output and the audio task core (Phase D increment 11).

The ESP32-P4 profile runs its ES8311 codec at 48000 Hz (16000 Hz before) with
the audio task pinned to core 1; the I2S DMA queue keeps at least the 23.2 ms
of four buffers at the engine rate; /api/runtime reports the audio task's
render time. The output stage at 48 kHz is checked sample by sample by the
golden harness (tests/golden/harness_audio.c, audio_clock.txt). See
docs/software/audio_engine.md#output-stage and #audio-task-core.
"""
from __future__ import annotations

import json
from pathlib import Path
import re
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

ENGINE_RATE = 22050
MIX_FRAMES = 128


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def dma_buffers(rate: int, min_ms: int = 0) -> int:
    """The rule of audio_i2s.c, written apart: ceil(4 x rate / 22050), at least 4,
    and at least ceil(min_ms x rate / 128000) (CONFIG_PRG32_AUDIO_QUEUE_MIN_MS)."""
    return max(4, -(-4 * rate // ENGINE_RATE), -(-min_ms * rate // (1000 * MIX_FRAMES)))


class ProfileTest(unittest.TestCase):
    def test_p4_profile_runs_at_48_khz_on_core_1(self) -> None:
        profile = read("profiles/sdkconfig.defaults.esp32p4")
        self.assertRegex(profile, r"(?m)^CONFIG_PRG32_AUDIO_SAMPLE_RATE=48000$")
        self.assertRegex(profile, r"(?m)^CONFIG_PRG32_AUDIO_TASK_CORE_1=y$")

    def test_single_core_profiles_keep_22050_hz(self) -> None:
        for name in ("sdkconfig.defaults", "sdkconfig.defaults.esp32c6",
                     "sdkconfig.defaults.qemu"):
            path = ROOT / "profiles" / name
            if path.exists():
                self.assertNotIn("CONFIG_PRG32_AUDIO_SAMPLE_RATE=48000",
                                 path.read_text(encoding="utf-8"), name)

    def test_es8311_has_a_coefficient_row_for_48_khz(self) -> None:
        """MCLK is 256 x fs (audio_es8311.c): 12.288 MHz at 48 kHz."""
        self.assertRegex(read("components/prg32_audio/audio_internal.h"),
                         r"#define PRG32_AUDIO_ES8311_MCLK_MULTIPLE 256u")
        es8311 = ROOT / "managed_components" / "espressif__es8311" / "es8311.c"
        if not es8311.exists():
            self.skipTest("managed_components not fetched (no firmware build yet)")
        self.assertIn("{12288000, 48000,", es8311.read_text(encoding="utf-8"))


class KconfigTest(unittest.TestCase):
    def test_sample_rate_range_reaches_48000(self) -> None:
        kconfig = read("components/prg32_audio/Kconfig")
        block = kconfig[kconfig.index("config PRG32_AUDIO_SAMPLE_RATE"):]
        self.assertRegex(block[:400], r"range 8000 48000")

    def test_task_core_choice_only_on_two_cores(self) -> None:
        kconfig = read("components/prg32_audio/Kconfig")
        self.assertIn("depends on PRG32_AUDIO_ENABLED && !FREERTOS_UNICORE", kconfig)
        for core in ("ANY", "0", "1"):
            self.assertIn(f"config PRG32_AUDIO_TASK_CORE_{core}\n", kconfig)
        integer = kconfig[kconfig.index("config PRG32_AUDIO_TASK_CORE\n"):]
        self.assertIn("default -1", integer.split("endmenu")[0])
        self.assertIn("#define CONFIG_PRG32_AUDIO_TASK_CORE -1",
                      read("components/prg32_audio/audio_config.h"))

    def test_task_is_pinned_to_the_configured_core(self) -> None:
        audio = read("components/prg32_audio/audio.c")
        self.assertIn("xTaskCreatePinnedToCore(audio_task", audio)
        self.assertNotIn("xTaskCreate(audio_task", audio)
        self.assertIn("? tskNO_AFFINITY", audio)


class DmaQueueTest(unittest.TestCase):
    def test_rule_in_the_driver(self) -> None:
        i2s = read("components/prg32_audio/audio_i2s.c")
        # In prg32_audio_i2s_dma_buffers() since Phase D increment 17, which
        # the audio stress report also calls.
        self.assertIn("(4u * sample_rate + PRG32_AUDIO_ENGINE_RATE - 1u) / PRG32_AUDIO_ENGINE_RATE", i2s)
        self.assertIn("return dma_buffers < 4u ? 4u : dma_buffers;", i2s)
        self.assertIn("chan_cfg.dma_desc_num = prg32_audio_i2s_dma_buffers(config->sample_rate);", i2s)

    def test_queue_time_never_shorter_than_at_the_engine_rate(self) -> None:
        floor_ms = 4 * MIX_FRAMES * 1000 / ENGINE_RATE        # 23.2 ms
        for rate in range(8000, 48001, 25):
            queue_ms = dma_buffers(rate) * MIX_FRAMES * 1000 / rate
            self.assertGreaterEqual(queue_ms + 1e-9, floor_ms, rate)
        self.assertEqual([dma_buffers(r) for r in (16000, 22050, 44100, 48000)], [4, 4, 8, 9])

    def test_minimum_queue_option(self) -> None:
        # Phase F increment 5: the ESP32-P4 profile asks for 64 ms, 24 buffers
        # at 48 kHz, so a 4 KiB sector erase (about 45 ms) fits in the queue.
        i2s = read("components/prg32_audio/audio_i2s.c")
        self.assertIn("CONFIG_PRG32_AUDIO_QUEUE_MIN_MS * sample_rate", i2s)
        kconfig = read("components/prg32_audio/Kconfig")
        self.assertRegex(kconfig, r"config PRG32_AUDIO_QUEUE_MIN_MS\n(.*\n){2}    default 0\n")
        profile = read("profiles/sdkconfig.defaults.esp32p4")
        match = re.search(r"(?m)^CONFIG_PRG32_AUDIO_QUEUE_MIN_MS=(\d+)$", profile)
        self.assertIsNotNone(match)
        self.assertEqual(dma_buffers(48000, int(match.group(1))), 24)
        self.assertEqual(dma_buffers(22050, 0), 4)     # QEMU keeps 23.2 ms
        # Phase F increment 6: the ESP32-C6 asks for 46 ms, 8 buffers at 22050 Hz.
        c6 = re.search(r"(?m)^CONFIG_PRG32_AUDIO_QUEUE_MIN_MS=(\d+)$",
                       read("profiles/sdkconfig.defaults.esp32c6"))
        self.assertIsNotNone(c6)
        self.assertEqual(dma_buffers(22050, int(c6.group(1))), 8)
        for other in ("profiles/sdkconfig.defaults", "profiles/sdkconfig.defaults.qemu"):
            self.assertNotIn("PRG32_AUDIO_QUEUE_MIN_MS", read(other))


class CpuCountersTest(unittest.TestCase):
    def test_stats_and_runtime_report_render_time_and_core(self) -> None:
        stats = read("components/prg32_audio/include/prg32_audio_stats.h")
        for field in ("uint32_t render_us;", "uint32_t render_max_us;", "int32_t task_core;"):
            self.assertIn(field, stats)
        http = read("components/prg32/prg32_http_games.c")
        for field, fmt in (("render_us", "%lu"), ("render_max_us", "%lu"), ("task_core", "%ld")):
            self.assertIn(f'\\"{field}\\":{fmt}', http)
            self.assertIn(f"audio.{field}", http)
        self.assertIn("char json[1536];", http)


class GoldenTest(unittest.TestCase):
    def test_vectors_cover_48_khz(self) -> None:
        vectors = json.loads(read("tests/golden/vectors.json"))["vectors"]
        self.assertIn("audio_bachdemo_p4_48000_mono.pcm", vectors)
        self.assertIn("audio_bachdemo_p4_cadence_mono.pcm", vectors)
        clock = read("tests/golden/expected/audio_clock.txt")
        self.assertRegex(clock, r"p4_48000: mono at 48000 Hz, no filter, .* 0 samples differ")
        self.assertRegex(clock, r"out48000: stereo at 48000 Hz, no filter, .* 0 samples differ")


if __name__ == "__main__":
    unittest.main()
