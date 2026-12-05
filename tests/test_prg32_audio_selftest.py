"""The audio self-test (Phase D increments 15 and 16): the firmware renders the
golden scenarios and a host compares their SHA-256 with tests/golden/vectors.json.

Checks the host comparison, that every output the firmware names has a
golden vector and the scenario and output counts match the table, that the
harness writes every audio PCM vector through the scenario file the firmware
builds, the scenarios' fixed 441-frame buffer, the firmware's data copies
against their vectors, the firmware's run (the audio task parked, the lock
kept, the state restored), and the HTTP endpoint, the device protocol
message, the HELLO capability, the SDK call, and the CLI command on the three
targets. The PCM itself is checked by tests/golden/golden.py. See
docs/software/audio_engine.md#board-pcm-self-test.
"""
from __future__ import annotations

from pathlib import Path
import hashlib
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


def scenario_table() -> list[tuple[str, str, bool]]:
    """(name, modes, only on a 32-voice build) for each row of k_scenarios."""
    source = read("components/prg32_audio/audio_selftest.c")
    table = source[source.index("k_scenarios[PRG32_AUDIO_SELFTEST_SCENARIOS]"):]
    table = table[:table.index("};")]
    rows = []
    only32 = False
    for line in table.splitlines():
        if line.startswith("#if CONFIG_PRG32_AUDIO_MAX_VOICES >= 32"):
            only32 = True
        elif line.startswith("#endif"):
            only32 = False
        row = re.search(r'\{"([a-z0-9_]+)", scenario_[a-z0-9_]+, (MODE_[A-Z]+), (?:true|false)\}',
                        line)
        if row:
            rows.append((row.group(1), row.group(2), only32))
    return rows


def outputs(rows) -> list[str]:
    names = []
    for name, modes, _ in rows:
        for mode in ("mono", "stereo"):
            if modes == "MODE_BOTH" or modes == f"MODE_{mode.upper()}":
                names.append(f"audio_{name}_{mode}.pcm")
    return names


def scenario_names() -> list[str]:
    return [name for name, _, _ in scenario_table()]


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
        rows = scenario_table()
        header = read("components/prg32_audio/include/prg32_audio_selftest.h")
        scenarios = [int(n) for n in re.findall(r"PRG32_AUDIO_SELFTEST_SCENARIOS (\d+)u", header)]
        counts = [int(n) for n in re.findall(r"PRG32_AUDIO_SELFTEST_OUTPUTS (\d+)u", header)]
        # First the 32-voice build (the ESP32-P4), then the others.
        self.assertEqual(scenarios, [len(rows), len([r for r in rows if not r[2]])])
        self.assertEqual(counts, [len(outputs(rows)), len(outputs([r for r in rows if not r[2]]))])
        vectors = load_vectors()
        for name in outputs(rows):
            self.assertIn(name, vectors)
        # Every audio PCM vector is a self-test output.
        pcm = {name for name in vectors if name.startswith("audio_") and name.endswith(".pcm")}
        self.assertEqual(pcm, set(outputs(rows)))

    def test_harness_and_firmware_build_the_same_file(self) -> None:
        self.assertIn('AUDIO / "audio_selftest.c"', read("tests/golden/golden.py"))
        self.assertIn('"audio_selftest.c"', read("components/prg32_audio/CMakeLists.txt"))
        harness = read("tests/golden/harness_audio.c")
        self.assertIn("prg32_audio_selftest_render_one(&sink, &g_selftest_data", harness)
        # The harness opens a PCM file only in the self-test sink, so every
        # audio PCM vector comes from audio_selftest.c.
        self.assertEqual(harness.count("open_out("), 2)
        for name in ("default_notes", "samples", "synth", "voices", "tracker", "sample_edges"):
            self.assertNotIn(f"static void scenario_{name}(", harness)

    def test_scenarios_keep_the_golden_buffer(self) -> None:
        # The boards' audio task uses 128-frame buffers; the scenarios time
        # their calls in 441-frame ones whatever the target.
        source = read("components/prg32_audio/audio_selftest.c")
        self.assertNotIn("PRG32_AUDIO_MIX_FRAMES", source)
        self.assertIn("#define PRG32_AUDIO_SELFTEST_FRAMES 441u",
                      read("components/prg32_audio/include/prg32_audio_selftest.h"))
        self.assertNotIn("freertos", source.lower().replace("no freertos", ""))

    def test_firmware_data_equals_the_vectors(self) -> None:
        vectors = load_vectors()
        sys.path.insert(0, str(ROOT / "tests" / "golden"))
        import golden
        cmake = read("components/prg32_audio/CMakeLists.txt")
        data_c = read("components/prg32_audio/audio_selftest_data.c")
        for vector, copy in golden.SELFTEST_DATA.items():
            path = ROOT / "components" / "prg32_audio" / "selftest" / copy
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            self.assertEqual(digest, vectors[vector]["sha256"], copy)
            self.assertIn(f'"selftest/{copy}"', cmake)
            self.assertIn(f"_binary_{copy.replace('.', '_')}_start", data_c)


class FirmwareTest(unittest.TestCase):
    def test_run_parks_the_task_and_restores_the_state(self) -> None:
        audio = read("components/prg32_audio/audio.c")
        run = audio[audio.index("int prg32_audio_selftest_run("):]
        park = run.index("s_park = true")
        take = run.index("xSemaphoreTake(s_lock, portMAX_DELAY)")
        save = run.index("memcpy(saved, &g_prg32_audio")
        render = run.index("prg32_audio_selftest_render(sink, prg32_audio_selftest_builtin_data())")
        restore = run.index("memcpy(&g_prg32_audio, saved")
        # The lock given back after the restore (an earlier give refuses a
        # run while the stress test is active, increment 17).
        give = run.index("xSemaphoreGive(s_lock)", restore)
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
