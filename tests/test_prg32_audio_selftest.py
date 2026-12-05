"""The audio self-test (Phase D increment 15): the firmware renders the golden
scenarios and a host compares their SHA-256 with tests/golden/vectors.json.

Checks the host comparison, that every output the firmware names has a
golden vector, that the harness and the firmware build the same scenario
file, the scenarios' fixed 441-frame buffer, the firmware's run (the audio
task parked, the lock kept, the state restored), and the HTTP endpoint, the
device protocol message, the HELLO capability, the SDK call, and the CLI
command on the three targets. The PCM itself is checked by
tests/golden/golden.py. See docs/software/audio_engine.md#board-pcm-self-test.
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
from prg32.esp32c6.audio_selftest_esp32c6 import compare, load_vectors  # noqa: E402


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def scenario_names() -> list[str]:
    source = read("components/prg32_audio/audio_selftest.c")
    table = source[source.index("k_scenarios[PRG32_AUDIO_SELFTEST_SCENARIOS]"):]
    table = table[:table.index("};")]
    return re.findall(r'\{"([a-z_]+)", scenario_[a-z_]+\}', table)


class CompareTest(unittest.TestCase):
    VECTORS = {
        "audio_a_mono.pcm": {"sha256": "aa", "bytes": 4},
        "audio_b_mono.pcm": {"sha256": "bb", "bytes": 8},
    }

    def test_rows_report_each_difference(self) -> None:
        rows = compare({"outputs": [
            {"file": "audio_a_mono.pcm", "bytes": 4, "sha256": "aa"},
            {"file": "audio_b_mono.pcm", "bytes": 8, "sha256": "cc"},
            {"file": "audio_b_mono.pcm", "bytes": 6, "sha256": "bb"},
            {"file": "audio_z_mono.pcm", "bytes": 4, "sha256": "aa"},
        ]}, self.VECTORS)
        self.assertEqual([row["match"] for row in rows], [True, False, False, False])
        self.assertEqual(rows[1]["reason"], "SHA-256 differs")
        self.assertIn("6 bytes, golden 8", rows[2]["reason"])
        self.assertEqual(rows[3]["reason"], "no golden vector of that name")

    def test_empty_reply_has_no_rows(self) -> None:
        self.assertEqual(compare({}, self.VECTORS), [])


class ScenarioTest(unittest.TestCase):
    def test_every_output_has_a_golden_vector(self) -> None:
        names = scenario_names()
        header = read("components/prg32_audio/include/prg32_audio_selftest.h")
        count = int(re.search(r"PRG32_AUDIO_SELFTEST_SCENARIOS (\d+)u", header).group(1))
        self.assertEqual(len(names), count)
        vectors = load_vectors()
        for name in names:
            for mode in ("mono", "stereo"):
                self.assertIn(f"audio_{name}_{mode}.pcm", vectors)

    def test_harness_and_firmware_build_the_same_file(self) -> None:
        self.assertIn('AUDIO / "audio_selftest.c"', read("tests/golden/golden.py"))
        self.assertIn('"audio_selftest.c"', read("components/prg32_audio/CMakeLists.txt"))
        harness = read("tests/golden/harness_audio.c")
        self.assertIn("prg32_audio_selftest_render(&sink)", harness)
        for name in scenario_names():
            self.assertNotIn(f"static void scenario_{name}(", harness)

    def test_scenarios_keep_the_golden_buffer(self) -> None:
        # The boards' audio task uses 128-frame buffers; the scenarios time
        # their calls in 441-frame ones whatever the target.
        source = read("components/prg32_audio/audio_selftest.c")
        self.assertNotIn("PRG32_AUDIO_MIX_FRAMES", source)
        self.assertIn("#define PRG32_AUDIO_SELFTEST_FRAMES 441u",
                      read("components/prg32_audio/include/prg32_audio_selftest.h"))
        self.assertNotIn("freertos", source.lower().replace("no freertos", ""))


class FirmwareTest(unittest.TestCase):
    def test_run_parks_the_task_and_restores_the_state(self) -> None:
        audio = read("components/prg32_audio/audio.c")
        run = audio[audio.index("int prg32_audio_selftest_run("):]
        park = run.index("s_park = true")
        take = run.index("xSemaphoreTake(s_lock, portMAX_DELAY)")
        save = run.index("memcpy(saved, &g_prg32_audio")
        render = run.index("prg32_audio_selftest_render(sink)")
        restore = run.index("memcpy(&g_prg32_audio, saved")
        give = run.index("xSemaphoreGive(s_lock)")
        self.assertLess(park, take)
        self.assertTrue(take < save < render < restore < give)
        # Both audio task loops (QEMU and I2S) stop rendering while parked.
        self.assertEqual(audio.count("if (s_park) {"), 2)

    def test_lock_survives_the_engine_reset(self) -> None:
        audio = read("components/prg32_audio/audio.c")
        lock = audio[audio.index("void prg32_audio_lock(void)"):]
        lock = lock[:lock.index("void prg32_audio_unlock(void)")]
        self.assertIn("s_lock", lock)
        self.assertNotIn("g_prg32_audio.lock", lock)
        self.assertIn("s_lock = g_prg32_audio.lock;", audio)
        self.assertIn("s_lock = NULL;", audio)

    def test_report_refuses_while_a_cartridge_runs(self) -> None:
        report = read("components/prg32/prg32_audio_selftest_report.c")
        self.assertLess(report.index("prg32_cart_is_loaded()"),
                        report.index("prg32_audio_selftest_run(&sink)"))
        self.assertIn("mbedtls_sha256_update", report)
        self.assertIn('"prg32_audio_selftest_report.c"', read("components/prg32/CMakeLists.txt"))

    def test_http_endpoint_is_registered_and_listed(self) -> None:
        http = read("components/prg32/prg32_http_games.c")
        self.assertIn('.uri = "/api/audio/selftest"', http)
        self.assertIn("httpd_register_uri_handler(server, &audio_selftest)", http)
        self.assertIn('\\"path\\":\\"/api/audio/selftest\\"', http)
        handlers = int(re.search(r"cfg\.max_uri_handlers = (\d+);", http).group(1))
        registered = http.count("httpd_register_uri_handler(server, &")
        scores = read("components/prg32/prg32_http_scores.c").count("httpd_register_uri_handler(server, &")
        self.assertGreaterEqual(handlers, registered + scores)


class ProtocolTest(unittest.TestCase):
    def test_message_number_matches_the_firmware(self) -> None:
        firmware = read("components/prg32/prg32_usb_protocol.c")
        number = int(re.search(r"MESSAGE_AUDIO_SELFTEST = (0x[0-9A-Fa-f]+),", firmware).group(1), 16)
        self.assertEqual(number, usb_protocol.AUDIO_SELFTEST)
        self.assertIn("case MESSAGE_AUDIO_SELFTEST:", firmware)
        self.assertIn('\\"audio_selftest\\"', firmware)
        self.assertIn("| `0x10` | AUDIO_SELFTEST |", read("docs/software/usb_protocol.md"))

    def test_sdk_requires_the_capability(self) -> None:
        class Client:
            def request(self, *args, **kwargs):
                raise AssertionError("no request without the capability")

        original = usb_protocol.hello
        usb_protocol.hello = lambda client: {"capabilities": ["upload", "run"]}
        try:
            with self.assertRaises(SystemExit):
                usb_protocol.audio_selftest(Client())
        finally:
            usb_protocol.hello = original

    def test_sdk_reads_every_page_of_one_run(self) -> None:
        pages = {
            0: {"ok": True, "run": 3, "count": 3, "outputs": [{"file": "a"}, {"file": "b"}], "next": 2},
            2: {"ok": True, "run": 3, "count": 3, "outputs": [{"file": "c"}]},
        }
        requests = []

        class Client:
            def request_json(self, message_type, value, timeout=None):
                self_requests = requests
                self_requests.append((message_type, value))
                return dict(pages[value.get("start", 0)])

        original = usb_protocol.hello
        usb_protocol.hello = lambda client: {"capabilities": ["audio_selftest"]}
        try:
            result = usb_protocol.audio_selftest(Client())
            self.assertEqual([o["file"] for o in result["outputs"]], ["a", "b", "c"])
            self.assertNotIn("next", result)
            self.assertEqual(requests, [(usb_protocol.AUDIO_SELFTEST, {}),
                                        (usb_protocol.AUDIO_SELFTEST, {"start": 2})])
            pages[2]["run"] = 4  # another host ran the test in between
            with self.assertRaises(SystemExit):
                usb_protocol.audio_selftest(Client())
        finally:
            usb_protocol.hello = original

    def test_cli_on_every_target(self) -> None:
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.audio_selftest_cli") as run:
            main(["qemu", "audio-selftest"])
            main(["esp32c6", "audio-selftest", "--url", "http://board"])
            main(["esp32p4", "audio-selftest", "--port", "/dev/x"])
        qemu, board, p4 = (call[0][0] for call in run.call_args_list)
        self.assertEqual(qemu.port, "socket://127.0.0.1:5555")
        self.assertEqual(board.url, "http://board")
        self.assertEqual(p4.port, "/dev/x")

if __name__ == "__main__":
    unittest.main()
