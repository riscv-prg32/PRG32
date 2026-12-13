"""The soak test (Phase D increment 18): a board runs a stored cartridge for a
long time while the host presses keys over POST /api/key, loads the HTTP
server with screenshot requests, and polls /api/runtime.

Checks the host's limits on made-up polls, the shared key parser behind the
device protocol's KEY message and POST /api/key, the new /api/runtime
fields, and the CLI command on both boards. The soak itself runs on the
boards (evidence/phase-d-inc18-2026-12-05). See
docs/software/audio_engine.md#board-soak-test.
"""
from __future__ import annotations

from pathlib import Path
import re
import sys
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32.esp32c6 import soak_esp32c6 as soak  # noqa: E402


def read(relative: str) -> str:
    return (ROOT / relative).read_text(encoding="utf-8")


def polls(count: int = 7, *, step_s: float = 10.0, fps: float = 30.0, **changes) -> list[dict]:
    """A minute of MODDemo polls every 10 s that meets every limit. A change
    given as a callable gets the poll index."""
    samples = []
    for i in range(count):
        sample = {
            "qemu": False, "uptime_ms": int(100_000 + i * step_s * 1000),
            "heap_free": 90_000, "heap_min": 70_000,
            "cart": {"name": "MODDemo", "loaded": True, "generation": 4},
            "diag": {"frame_count": int(1000 + i * step_s * fps)},
            "audio": {"running": True, "engine_rate": 22050,
                      "engine_frames": int(5_000_000 + i * step_s * 22050), "underruns": 25},
        }
        for name, value in changes.items():
            value = value(i) if callable(value) else value
            section, _, field = name.partition("__")
            if field:
                sample[section] = {**sample[section], field: value}
            else:
                sample[section] = value
        samples.append(sample)
    return samples


KEYS = {"accepted": 20, "errors": 0}
LOAD = {"requests": 30, "errors": 0}


def check(samples, **kwargs):
    arguments = {"minutes": 1.0, "cartridge": "MODDemo", "keys": KEYS, "load": LOAD}
    arguments.update(kwargs)
    return soak.evaluate(samples, **arguments)


def failed_names(rows) -> list[str]:
    return [row["name"] for row in soak.failed(rows)]


class LimitsTest(unittest.TestCase):
    def test_a_good_run_meets_every_limit(self) -> None:
        rows = check(polls())
        self.assertEqual(soak.failed(rows), [])
        self.assertTrue(all(row["ok"] is True for row in rows))

    def test_each_limit_fails_on_its_own(self) -> None:
        cases = {
            "run time s": (polls(5), {}),
            "cartridge ran throughout": (polls(cart__generation=lambda i: 4 if i < 3 else 5), {}),
            "underruns": (polls(audio__underruns=lambda i: 25 + (i == 6)), {}),
            "engine frames/s": (polls(audio__engine_frames=lambda i: 5_000_000 + i * 218_000), {}),
            "audio running": (polls(audio__running=lambda i: i != 3), {}),
            "lowest frames/s": (polls(diag__frame_count=lambda i: 1000 + i * 300 - (200 if i >= 4 else 0)), {}),
            "heap after": (polls(), {"heap_end": 85_000}),
            "heap minimum": (polls(heap_min=4000), {}),
            "polls": (polls(), {"polls_failed": 2}),
            "keys": (polls(), {"keys": {"accepted": 19, "errors": 1}}),
            "HTTP load": (polls(), {"load": {"requests": 30, "errors": 5}}),
        }
        for name, (samples, kwargs) in cases.items():
            with self.subTest(name=name):
                self.assertEqual(failed_names(check(samples, **kwargs)), [name])

    def test_a_restart_is_caught(self) -> None:
        # Uptime and frames start again from zero. The frame rate check fails
        # with it: a restart also stops the cartridge.
        restarted = polls(uptime_ms=lambda i: 100_000 + i * 10_000 if i < 4 else (i - 3) * 10_000,
                          diag__frame_count=lambda i: 1000 + i * 300 if i < 4 else (i - 3) * 300)
        names = failed_names(check(restarted))
        self.assertIn("no restart", names)
        self.assertEqual({row["name"]: row for row in check(polls())}["no restart"]["value"], "none")

    def test_timing_does_not_apply_on_qemu(self) -> None:
        rows = {row["name"]: row for row in check(polls(qemu=True, audio__underruns=lambda i: i))}
        self.assertIsNone(rows["underruns"]["ok"])
        self.assertIsNone(rows["engine frames/s"]["ok"])

    def test_without_keys_or_load_those_rows_do_not_apply(self) -> None:
        rows = {row["name"]: row for row in check(polls(), keys=None, load=None)}
        self.assertIsNone(rows["keys"]["ok"])
        self.assertIsNone(rows["HTTP load"]["ok"])

    def test_windows(self) -> None:
        rows = soak.windows(polls(3))
        self.assertEqual([row["fps"] for row in rows], [30.0, 30.0])
        self.assertEqual([row["engine_rate"] for row in rows], [22050.0, 22050.0])

    def test_empty_run_fails_without_dividing_by_zero(self) -> None:
        self.assertTrue(soak.failed(check([])))


class FirmwareTest(unittest.TestCase):
    def test_key_parser_is_shared(self) -> None:
        protocol = read("components/prg32/prg32_usb_protocol.c")
        http = read("components/prg32/prg32_http_games.c")
        for source in (protocol, http):
            self.assertIn("prg32_key_request_apply(", source)
            self.assertIn("prg32_key_request_add_active(root);", source)
        # The parser lives in one place only.
        self.assertNotIn("key_mask_from_json", protocol)
        self.assertIn('"prg32_key_request.c"', read("components/prg32/CMakeLists.txt"))

    def test_key_errors_are_unchanged(self) -> None:
        parser = read("components/prg32/prg32_key_request.c")
        for error in ("invalid key request", "invalid key action", "keys must be an array",
                      "unknown key %.16s", "missing keys", "invalid hold_ms"):
            self.assertIn(f'"{error}"', parser, error)
        # A protocol upload still refuses keys before the parser runs.
        protocol = read("components/prg32/prg32_usb_protocol.c")
        handler = protocol[protocol.index("static void handle_key("):]
        self.assertLess(handler.index('"upload in progress"'), handler.index("prg32_key_request_apply("))

    def test_http_key_route_is_registered_and_listed(self) -> None:
        http = read("components/prg32/prg32_http_games.c")
        self.assertIn('.uri = "/api/key"', http)
        self.assertIn("httpd_register_uri_handler(server, &key_post)", http)
        self.assertIn('\\"method\\":\\"POST\\",\\"path\\":\\"/api/key\\"', http)
        # A refusal is a real 400: a bare number would answer 500.
        handler = http[http.index("static esp_err_t post_key("):http.index("static esp_err_t get_memory(")]
        self.assertNotRegex(handler, r"httpd_resp_send_err\(req, \d")
        self.assertIn("httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);", handler)
        handlers = int(re.search(r"cfg\.max_uri_handlers = (\d+);", http).group(1))
        registered = http.count("httpd_register_uri_handler(server, &")
        scores = read("components/prg32/prg32_http_scores.c").count("httpd_register_uri_handler(server, &")
        self.assertGreaterEqual(handlers, registered + scores)

    def test_runtime_reports_uptime_and_heap(self) -> None:
        http = read("components/prg32/prg32_http_games.c")
        runtime = http[http.index("static esp_err_t send_runtime("):]
        runtime = runtime[:runtime.index("\n}\n")]
        for field in ("uptime_ms", "heap_free", "heap_min"):
            self.assertIn(f'\\"{field}\\":%lu', runtime, field)
        # Least free internal heap since boot (prg32_heap.h: PSRAM left out).
        self.assertIn("prg32_heap_min_free()", runtime)
        # The widest reply still fits the buffer: every number at its widest,
        # every string (version, magic, cartridge name, true/false) at most
        # the cartridge name's length.
        size = int(re.search(r"char json\[(\d+)\];", runtime).group(1))
        body = runtime[runtime.index('"{"'):runtime.index("PRG32_FIRMWARE_VERSION,")]
        text = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', body)).replace('\\"', '"')
        name_len = int(re.search(r"#define PRG32_CART_NAME_LEN (\d+)",
                                 read("components/prg32/include/prg32.h")).group(1))
        widths = {"%llu": 20, "%lu": 10, "%ld": 11, "%u": 10, "%s": name_len}
        widest = len(text)
        for conversion, width in widths.items():
            widest += text.count(conversion) * (width - len(conversion))
            text = text.replace(conversion, "")
        self.assertLess(widest, size)


class CliTest(unittest.TestCase):
    def test_cli_on_both_boards(self) -> None:
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.soak_cli") as run:
            main(["esp32c6", "soak", "--url", "http://board"])
            main(["esp32p4", "soak", "--url", "http://board", "--minutes", "2", "--keys", "", "--no-load"])
        c6, p4 = (call[0][0] for call in run.call_args_list)
        self.assertEqual((c6.minutes, c6.cartridge, c6.no_load), (30.0, "MODDemo", False))
        self.assertEqual(c6.keys, "START,LEFT,RIGHT,UP,DOWN,B")
        self.assertEqual((p4.minutes, p4.keys, p4.no_load), (2.0, "", True))

    def test_default_keys_leave_out_the_song_stop(self) -> None:
        # MODDemo stops its song on A; a soak must keep the audio playing.
        self.assertNotIn("A", soak.DEFAULT_KEYS)
        from prg32.usb_protocol import KEYS
        self.assertTrue(set(soak.DEFAULT_KEYS) <= set(KEYS))


if __name__ == "__main__":
    unittest.main()
