"""Tests for the reset reason (Phase F increment 14).

A board that restarts during a test now says why: the platform primitive
prg32_port_reset_reason() (prg32_port.c) names ESP-IDF's esp_reset_reason(),
GET /api/runtime and HELLO's `runtime` report it with `uptime_ms`, and
`save-wear` and `soak` read it when the board restarted. These tests keep
the name table complete, the replies within their buffers, and the host
tools' restart checks right on made-up boards.
"""

from __future__ import annotations

import argparse
import os
import re
import sys
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32.esp32c6 import save_wear_esp32c6 as wear  # noqa: E402
from prg32.esp32c6 import soak_esp32c6 as soak  # noqa: E402
from prg32.save.transfer import HttpSaves, ProtocolSaves  # noqa: E402

PRG32 = ROOT / "components/prg32"
NAMES = ("POWERON", "EXT", "SW", "PANIC", "INT_WDT", "TASK_WDT", "WDT", "DEEPSLEEP", "BROWNOUT", "SDIO",
         "USB", "JTAG", "EFUSE", "PWR_GLITCH", "CPU_LOCKUP", "UNKNOWN")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


def widest(fmt: str, string_width: int) -> int:
    """Length of a printf format with every number at its widest."""
    widths = {"%llu": 20, "%lu": 10, "%ld": 11, "%u": 10, "%s": string_width}
    total = len(fmt)
    for conversion, width in widths.items():
        total += fmt.count(conversion) * (width - len(conversion))
        fmt = fmt.replace(conversion, "")
    return total


class FirmwareTests(unittest.TestCase):
    def test_every_reset_reason_has_a_name(self):
        body = function_body((PRG32 / "prg32_port.c").read_text(), "const char *prg32_port_reset_reason(void) {")
        self.assertIn("esp_reset_reason()", body)
        cases = dict(re.findall(r"case ESP_RST_(\w+):\s+return \"(\w+)\";", body))
        self.assertEqual({name: name for name in NAMES if name != "UNKNOWN"}, cases)
        self.assertIn('default:                 return "UNKNOWN";', body)
        header = Path(os.environ.get("IDF_PATH", Path.home() / "esp-idf")) / \
            "components/esp_system/include/esp_system.h"
        if header.exists():   # every value ESP-IDF defines is named
            values = set(re.findall(r"ESP_RST_(\w+),", header.read_text()))
            self.assertEqual(values - {"UNKNOWN"}, set(cases))
        self.assertIn("const char *prg32_port_reset_reason(void);", (PRG32 / "prg32_port.h").read_text())
        self.assertIn('"last reset: %s", prg32_port_reset_reason()', (PRG32 / "prg32_port.c").read_text())

    def test_http_runtime_reports_it(self):
        runtime = function_body((PRG32 / "prg32_http_games.c").read_text(), "static esp_err_t send_runtime(")
        self.assertIn('\\"reset_reason\\":\\"%s\\",', runtime)
        self.assertIn("prg32_port_reset_reason(),", runtime)
        # The reply's width is checked with every string field by
        # tests/test_prg32_soak.py; the longest reset name is shorter than a
        # cartridge name.
        self.assertLess(max(len(n) for n in NAMES), 31)

    def test_hello_reports_it_and_fits(self):
        hello = function_body((PRG32 / "prg32_usb_protocol.c").read_text(), "static void handle_hello(")
        self.assertIn('\\"uptime_ms\\":%lu,\\"reset_reason\\":\\"%s\\"}}', hello)
        self.assertIn("prg32_port_reset_reason());", hello)
        size = int(re.search(r"char json\[(\d+)\];", hello).group(1))
        start = hello.index("snprintf(json, sizeof(json),")
        call = hello[start:hello.index("keys, PRG32_FIRMWARE_VERSION", start)]
        # The format is built from string literals and the Wi-Fi capability
        # macro ("" or ",\"wifi\"").
        fmt = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call)).replace('\\"', '"') + ',"wifi"'
        keys = int(re.search(r"char keys\[(\d+)\]", hello).group(1)) - 1
        # The four %s, in order: the keys list (its buffer), the firmware
        # version (`git describe --tags --dirty`: 64 is generous), the IDF
        # target, and the reset name; the profile ID is cut at 63 (%.63s).
        self.assertEqual(4, fmt.count("%s"))
        self.assertEqual(1, fmt.count("%.63s"))
        strings = keys + 64 + 16 + max(len(n) for n in NAMES) + 63
        self.assertLess(widest(fmt.replace("%s", "").replace("%.63s", ""), 0) + strings, size)


class FakeSaves:
    def __init__(self, uptimes, reason="SW", fail_at=None):
        self.uptimes = list(uptimes)
        self.reason = reason
        self.closed = 0

    def runtime(self):
        value = self.uptimes.pop(0) if len(self.uptimes) > 1 else self.uptimes[0]
        if value is None:
            raise SystemExit("cannot reach http://<board>: timed out")
        return {"uptime_ms": value, "reset_reason": self.reason}

    def close(self):
        self.closed += 1


class HostToolTests(unittest.TestCase):
    def test_board_state(self):
        self.assertEqual({"uptime_ms": 5000, "reset_reason": "SW"}, wear.board_state(FakeSaves([5000])))
        self.assertEqual({}, wear.board_state(FakeSaves([None])))      # no answer

        class Old:
            def runtime(self):
                return {"heap_free": 1}        # firmware before increment 14
        self.assertEqual({}, wear.board_state(Old()))
        self.assertEqual({}, wear.board_state(object()))   # a transport without runtime()

    def test_restarted_between(self):
        before = {"uptime_ms": 100_000}
        self.assertFalse(wear.restarted_between(before, {"uptime_ms": 160_000}, 60.0))
        self.assertFalse(wear.restarted_between(before, {"uptime_ms": 157_000}, 60.0))   # within 5 s
        self.assertTrue(wear.restarted_between(before, {"uptime_ms": 20_000}, 60.0))
        self.assertTrue(wear.restarted_between(before, {"uptime_ms": 150_000}, 60.0))
        self.assertFalse(wear.restarted_between({}, {"uptime_ms": 1}, 60.0))

    def args(self):
        return argparse.Namespace(size=64, writes=10, rate=None, endurance=100_000, same=False, out=None,
                                  url="http://<board>", port=None, baud="115200", timeout=1.0)

    def test_a_restart_during_a_passing_run_fails_it(self):
        saves = FakeSaves([600_000, 3_000], reason="INT_WDT")
        record = {"errors": [], "passed": True, "writes": []}
        with mock.patch.object(wear, "_connect", return_value=saves), \
                mock.patch.object(wear, "run_wear", return_value=record), \
                mock.patch.object(wear, "print_record"), \
                redirect_stdout(StringIO()), redirect_stderr(StringIO()), \
                self.assertRaises(SystemExit):
            wear.save_wear_cli(self.args())
        self.assertFalse(record["passed"])
        self.assertIn("restarted during the run (up 3.0 s, last reset INT_WDT)", record["errors"][0])
        self.assertEqual(1, saves.closed)

    def test_a_stopped_run_names_the_restart(self):
        first = FakeSaves([600_000])
        again = FakeSaves([4_000], reason="PANIC")
        out = StringIO()
        with mock.patch.object(wear, "_connect", side_effect=[first, again]), \
                mock.patch.object(wear, "run_wear", side_effect=SystemExit("cannot reach: timed out")), \
                redirect_stdout(out), redirect_stderr(out), self.assertRaises(SystemExit):
            wear.save_wear_cli(self.args())
        self.assertIn("up 4.0 s, last reset PANIC: it restarted during the run", out.getvalue())
        self.assertEqual(1, first.closed)    # closed once, before the port is opened again
        self.assertEqual(1, again.closed)

    def test_the_transports_read_the_runtime(self):
        http = HttpSaves("http://<board>")
        with mock.patch.object(http, "request", return_value=b'{"uptime_ms":12,"reset_reason":"SW"}') as get:
            self.assertEqual({"uptime_ms": 12, "reset_reason": "SW"}, http.runtime())
        get.assert_called_once_with("/api/runtime")
        protocol = ProtocolSaves(client=None)
        with mock.patch("prg32.usb_protocol.hello", return_value={"runtime": {"uptime_ms": 7}}):
            self.assertEqual({"uptime_ms": 7}, protocol.runtime())
        with mock.patch("prg32.usb_protocol.hello", return_value={"ok": True}):
            self.assertEqual({}, protocol.runtime())

    def test_soak_names_the_reset_reason(self):
        samples = []
        for i in range(7):
            uptime = 100_000 + i * 10_000 if i < 4 else (i - 3) * 10_000
            samples.append({"uptime_ms": uptime, "reset_reason": "BROWNOUT" if i >= 4 else "POWERON",
                            "diag": {"frame_count": uptime // 33}, "cart": {"name": "MODDemo", "loaded": True},
                            "audio": {"engine_frames": uptime * 22, "underruns": 0},
                            "heap_free": 90_000, "heap_min": 70_000})
        rows = {row["name"]: row for row in soak.evaluate(samples, minutes=1.0, cartridge="MODDemo",
                                                          keys={"accepted": 20, "errors": 0},
                                                          load={"requests": 30, "errors": 0})}
        self.assertEqual("restarted (last reset BROWNOUT)", rows["no restart"]["value"])
        self.assertFalse(rows["no restart"]["ok"])


if __name__ == "__main__":
    unittest.main()
