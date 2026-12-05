"""The audio stress test (Phase D increment 17): a firmware task drives the
engine as hard as a cartridge could while the audio task plays, and a host
checks the reported underruns, longest buffer, CPU share, engine rate, stacks
and heap against its limits.

Checks the host's limits on made-up replies, the firmware's run (the state
saved under the engine lock and restored, the run ended before a cartridge
load clears the assets, the self-test and the stress run kept apart), the
DMA queue the report states, and the HTTP endpoint, the device protocol
message, the HELLO capability, the SDK call, and the CLI command on the three
targets. The run itself is checked on the targets
(evidence/phase-d-inc17-2026-12-05). See
docs/software/audio_engine.md#board-stress-test.
"""
from __future__ import annotations

from pathlib import Path
import re
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32 import usb_protocol  # noqa: E402
from prg32.esp32c6 import audio_stress_esp32c6 as stress  # noqa: E402


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def good_reply(**changes) -> dict:
    """A 60 s ESP32-C6 run that meets every limit."""
    reply = {
        "ok": True, "state": "done", "run": 1, "seconds": 60, "elapsed_us": 60_000_000,
        "target": "esp32c6", "qemu": False, "voices": 8, "engine_rate": 22050,
        "output_rate": 22050, "buffer_us": 5804, "queue_us": 23219, "tick_ms": 20,
        "ticks": 2990, "calls": 200_000, "frames": 1_323_000, "underruns": 0,
        "render_us": 21_000_000, "render_max_us": 7000, "stack_free": 1200,
        "driver_stack_free": 2000, "heap_before": 100_000, "heap_after": 99_800,
        "heap_min": 90_000, "mod_restarts": 0, "stolen": 10, "overridden": 0,
        "dropped": 0, "sched_late": 0, "sched_refused": 2990, "reserve_refused": 5,
        "stale": 3,
    }
    reply.update(changes)
    return reply


def by_name(rows) -> dict:
    return {row["name"]: row for row in rows}


class LimitsTest(unittest.TestCase):
    def test_a_good_run_meets_every_limit(self) -> None:
        rows = stress.evaluate(good_reply())
        self.assertEqual(stress.failed(rows), [])
        self.assertTrue(all(row["ok"] is True for row in rows))

    def test_each_limit_fails_on_its_own(self) -> None:
        cases = {
            "state": {"state": "stopped"},
            "underruns": {"underruns": 1},
            "longest buffer us": {"render_max_us": 23219},
            "audio task CPU": {"render_us": 49_000_000},
            "engine frames/s": {"frames": 1_300_000},
            "audio task stack free": {"stack_free": 400},
            "driver stack free": {"driver_stack_free": 100},
            "heap after": {"heap_after": 98_900},
            "driver ticks": {"ticks": 2600, "sched_refused": 2600},
            "queue kept full": {"sched_refused": 2600},
        }
        for name, change in cases.items():
            with self.subTest(name=name):
                failed = [row["name"] for row in stress.failed(stress.evaluate(good_reply(**change)))]
                self.assertEqual(failed, [name])

    def test_timing_does_not_apply_on_qemu(self) -> None:
        rows = by_name(stress.evaluate(good_reply(qemu=True, underruns=0, render_us=0,
                                                  render_max_us=0, queue_us=0, frames=0)))
        for name in ("underruns", "longest buffer us", "audio task CPU", "engine frames/s"):
            self.assertIsNone(rows[name]["ok"], name)
        self.assertEqual(stress.failed(rows.values()), [])

    def test_engine_rate_tolerance(self) -> None:
        # 0.4 % slow passes, 0.6 % slow does not.
        self.assertTrue(by_name(stress.evaluate(good_reply(frames=1_317_708)))["engine frames/s"]["ok"])
        self.assertFalse(by_name(stress.evaluate(good_reply(frames=1_315_062)))["engine frames/s"]["ok"])

    def test_heap_read_after_the_load_wins(self) -> None:
        # heap_after taken during a load request; heap_now after it ended.
        rows = by_name(stress.evaluate(good_reply(heap_after=98_000, heap_now=99_900)))
        self.assertTrue(rows["heap after"]["ok"])
        rows = by_name(stress.evaluate(good_reply(heap_now=98_000)))
        self.assertFalse(rows["heap after"]["ok"])

    def test_empty_reply_fails_without_dividing_by_zero(self) -> None:
        self.assertTrue(stress.failed(stress.evaluate({})))


class FirmwareTest(unittest.TestCase):
    def test_driver_is_built(self) -> None:
        self.assertIn('"audio_stress.c"', read("components/prg32_audio/CMakeLists.txt"))
        self.assertIn('"prg32_audio_stress_report.c"', read("components/prg32/CMakeLists.txt"))

    def test_limits_of_the_run_length_agree(self) -> None:
        header = read("components/prg32_audio/include/prg32_audio_stress.h")
        self.assertIn("#define PRG32_AUDIO_STRESS_MAX_SECONDS 600u", header)
        self.assertEqual(usb_protocol.AUDIO_STRESS_MAX_SECONDS, 600)
        tick = int(re.search(r"#define PRG32_AUDIO_STRESS_TICK_MS (\d+)u", header).group(1))
        self.assertEqual(tick % 10, 0, "a whole number of 100 Hz FreeRTOS ticks")

    def test_state_is_saved_under_the_lock_and_restored(self) -> None:
        driver = read("components/prg32_audio/audio_stress.c")
        start = driver[driver.index("int prg32_audio_stress_start("):]
        self.assertLess(start.index("prg32_audio_lock();"),
                        start.index("memcpy(saved, &g_prg32_audio"))
        self.assertIn("prg32_audio_selftest_active()", start)
        restore = driver[driver.index("static void restore_state("):]
        restore = restore[:restore.index("\n}\n")]
        for kept in ("clock_ms", "clock_remainder", "rendered_frames", "resampler", "lock", "task"):
            self.assertIn(f"saved->{kept} = g_prg32_audio.{kept}"
                          if kept != "resampler" else "&saved->resampler", restore, kept)
        # The loss counters are read before the restore brings back the old ones.
        task = driver[driver.index("static void stress_task("):]
        self.assertLess(task.index("prg32_audio_get_stats(&end.stats);\n        if (s_stop == STOP_ABORT)"),
                        task.index("restore_state(s_saved);\n            end.state"))

    def test_cartridge_load_ends_a_run_first(self) -> None:
        cart = read("components/prg32/prg32_cart.c")
        load = cart[cart.index("prg32_perf_abort();"):]
        self.assertLess(load.index("prg32_audio_stress_abort();"),
                        load.index("prg32_audio_clear_assets();"))

    def test_selftest_and_stress_never_run_together(self) -> None:
        audio = read("components/prg32_audio/audio.c")
        run = audio[audio.index("int prg32_audio_selftest_run("):]
        self.assertLess(run.index("xSemaphoreTake(s_lock, portMAX_DELAY);"),
                        run.index("prg32_audio_stress_running()"))
        self.assertIn("prg32_audio_stress_running()",
                      read("components/prg32/prg32_audio_selftest_report.c"))

    def test_report_refuses_while_a_cartridge_runs(self) -> None:
        report = read("components/prg32/prg32_audio_stress_report.c")
        self.assertLess(report.index("prg32_cart_is_loaded()"), report.index("prg32_audio_stress_start("))
        for field in ("underruns", "render_max_us", "queue_us", "stack_free", "heap_before",
                      "heap_after", "heap_now", "ticks", "tick_ms", "frames", "sched_refused", "qemu"):
            self.assertIn(f'"{field}"', report, field)

    def test_queue_uses_the_i2s_formula(self) -> None:
        i2s = read("components/prg32_audio/audio_i2s.c")
        self.assertIn("chan_cfg.dma_desc_num = prg32_audio_i2s_dma_buffers(config->sample_rate);", i2s)
        self.assertIn("prg32_audio_i2s_dma_buffers(g_prg32_audio.output_rate)",
                      read("components/prg32_audio/audio_stress.c"))

    def test_http_endpoint_is_registered_and_listed(self) -> None:
        http = read("components/prg32/prg32_http_games.c")
        self.assertEqual(http.count('.uri = "/api/audio/stress"'), 2)
        self.assertIn("httpd_register_uri_handler(server, &audio_stress_post)", http)
        self.assertIn("httpd_register_uri_handler(server, &audio_stress_get)", http)
        self.assertIn('\\"method\\":\\"POST\\",\\"path\\":\\"/api/audio/stress\\"', http)
        self.assertIn('\\"method\\":\\"GET\\",\\"path\\":\\"/api/audio/stress\\"', http)
        handlers = int(re.search(r"cfg\.max_uri_handlers = (\d+);", http).group(1))
        registered = http.count("httpd_register_uri_handler(server, &")
        scores = read("components/prg32/prg32_http_scores.c").count("httpd_register_uri_handler(server, &")
        self.assertGreaterEqual(handlers, registered + scores)


class ProtocolTest(unittest.TestCase):
    def test_message_number_matches_the_firmware(self) -> None:
        firmware = read("components/prg32/prg32_usb_protocol.c")
        number = int(re.search(r"MESSAGE_AUDIO_STRESS = (0x[0-9A-Fa-f]+),", firmware).group(1), 16)
        self.assertEqual(number, usb_protocol.AUDIO_STRESS)
        self.assertIn("case MESSAGE_AUDIO_STRESS:", firmware)
        self.assertIn('\\"audio_stress\\"', firmware)
        self.assertIn("| `0x11` | AUDIO_STRESS |", read("docs/software/usb_protocol.md"))

    def test_sdk_requests(self) -> None:
        requests = []

        class Client:
            def request_json(self, message_type, value, timeout=None):
                requests.append((message_type, value))
                return {"ok": True, "state": "running"}

        usb_protocol.audio_stress(Client(), seconds=30)
        usb_protocol.audio_stress(Client(), stop=True)
        usb_protocol.audio_stress(Client())
        self.assertEqual(requests, [(usb_protocol.AUDIO_STRESS, {"seconds": 30}),
                                    (usb_protocol.AUDIO_STRESS, {"stop": True}),
                                    (usb_protocol.AUDIO_STRESS, {})])
        with self.assertRaises(SystemExit):
            usb_protocol.audio_stress(Client(), seconds=601)
        with self.assertRaises(ValueError):
            usb_protocol.audio_stress(Client(), seconds=5, stop=True)

    def test_capability(self) -> None:
        with mock.patch.object(usb_protocol, "hello", return_value={"capabilities": ["audio_selftest"]}):
            self.assertFalse(usb_protocol.has_audio_stress(object()))
        with mock.patch.object(usb_protocol, "hello", return_value={"capabilities": ["audio_stress"]}):
            self.assertTrue(usb_protocol.has_audio_stress(object()))

    def test_cli_on_every_target(self) -> None:
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.audio_stress_cli") as run:
            main(["qemu", "audio-stress", "--seconds", "20"])
            main(["esp32c6", "audio-stress", "--url", "http://board", "--load-url", "http://board"])
            main(["esp32p4", "audio-stress", "--port", "/dev/x"])
        qemu, board, p4 = (call[0][0] for call in run.call_args_list)
        self.assertEqual(qemu.port, "socket://127.0.0.1:5555")
        self.assertEqual(qemu.seconds, 20)
        self.assertEqual(board.url, "http://board")
        self.assertEqual(board.load_url, "http://board")
        self.assertEqual(board.seconds, 60)
        self.assertEqual(p4.port, "/dev/x")


if __name__ == "__main__":
    unittest.main()
