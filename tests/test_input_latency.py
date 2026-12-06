"""USB input timing (Phase E increment 4): GET /api/input/latency, the
firmware's histograms, and `prg32 esp32p4 input-latency`."""

from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32.esp32p4.input_latency import (DECODE_P95_LIMIT_US, largest,  # noqa: E402
                                         percentile, summarize, window)

COMPONENT = ROOT / "components" / "prg32"


def reading(decode=None, read=None, interval=None, reports=0, changes=0, devices=3,
            max_devices=3) -> dict:
    """A /api/input/latency reply; each histogram given as {bucket: count}."""
    def hist(buckets, width, maximum=0):
        buckets = buckets or {}
        count = sum(buckets.values())
        return {"bucket_us": width, "count": count, "overflow": 0, "max_us": maximum,
                "total_us": sum((i * width + width // 2) * c for i, c in buckets.items()),
                "buckets": [[i, c] for i, c in sorted(buckets.items())]}
    return {"usb_hid": True, "devices": devices, "max_devices": max_devices,
            "reports": reports, "changes": changes,
            "decode": hist(decode, 5, 40), "read": hist(read, 250, 9000),
            "interval": hist(interval, 125, 8000)}


def index_json(variant: bool) -> str:
    """The /api index reply of prg32_http_games.c, with every #if taken
    (variant True) or every #else taken (False)."""
    source = (COMPONENT / "prg32_http_games.c").read_text(encoding="utf-8")
    body = source[source.index("static esp_err_t send_api_index"):]
    body = body[body.index("httpd_resp_sendstr(req,") + len("httpd_resp_sendstr(req,"):]
    body = body[:body.index(");\n")]
    keep, stack, text = True, [], []
    for line in body.splitlines():
        stripped = line.strip()
        if stripped.startswith("#if"):
            stack.append(keep)
            keep = keep and variant
        elif stripped.startswith("#else"):
            keep = stack[-1] and not variant
        elif stripped.startswith("#endif"):
            keep = stack.pop()
        elif keep:
            text.extend(re.findall(r'"((?:[^"\\]|\\.)*)"', line))
    return "".join(text).replace('\\"', '"')


class HistogramWindowTest(unittest.TestCase):
    def test_window_subtracts_readings(self) -> None:
        before = reading(decode={1: 10, 2: 5}, reports=15, changes=4)
        after = reading(decode={1: 30, 2: 5, 7: 1}, reports=36, changes=10)
        hist = window(before["decode"], after["decode"])
        self.assertEqual(hist["count"], 21)
        self.assertEqual(hist["buckets"], {1: 20, 7: 1})
        self.assertEqual(percentile(hist, 50), 9)      # bucket 1 of 5 us
        self.assertEqual(percentile(hist, 100), 39)    # bucket 7
        self.assertEqual(largest(hist), 39)

    def test_empty_and_overflow(self) -> None:
        empty = window(reading()["read"], reading()["read"])
        self.assertEqual(percentile(empty, 95), 0)
        self.assertIsNone(largest(empty))
        before = reading(read={2: 1})
        after = reading(read={2: 1})
        after["read"]["count"] += 1
        after["read"]["overflow"] += 1
        hist = window(before["read"], after["read"])
        self.assertIsNone(percentile(hist, 95))        # in the overflow
        self.assertIsNone(largest(hist))

    def test_new_maximum_belongs_to_the_window(self) -> None:
        before = reading(decode={1: 1})
        after = reading(decode={1: 2})
        after["decode"]["max_us"] = 60
        self.assertEqual(largest(window(before["decode"], after["decode"])), 60)

    def test_checks(self) -> None:
        before = reading(reports=0, changes=0, max_devices=3)
        after = reading(decode={3: 99, 900: 0}, read={8: 50}, interval={64: 40},
                        reports=99, changes=50, max_devices=3)
        result = summarize(before, after, 3)
        self.assertTrue(all(check["ok"] for check in result["checks"]), result["checks"])
        self.assertEqual(result["decode"]["p95_us"], 19)
        slow = reading(decode={999: 0}, reports=1, changes=1, max_devices=2)
        slow["decode"] = {"bucket_us": 5, "count": 1, "overflow": 1, "max_us": 6000,
                          "total_us": 6000, "buckets": []}
        result = summarize(before, slow, 3)
        failed = [c["name"] for c in result["checks"] if not c["ok"]]
        self.assertEqual(failed, [f"decode p95 under {DECODE_P95_LIMIT_US} us",
                                  "at least 3 HID interfaces open at once"])
        with self.assertRaises(SystemExit):
            summarize(before, {"usb_hid": False}, 3)
        # Nothing measured: the decode check cannot pass.
        idle = summarize(before, reading(), 3)
        self.assertFalse(idle["checks"][1]["ok"])


class FirmwareSourceTest(unittest.TestCase):
    def test_route_and_index(self) -> None:
        http = (COMPONENT / "prg32_http_games.c").read_text(encoding="utf-8")
        self.assertIn('.uri = "/api/input/latency"', http)
        self.assertIn("prg32_usb_hid_latency_json()", http)
        for variant in (True, False):
            endpoints = json.loads(index_json(variant))["endpoints"]
            paths = [(e["method"], e["path"]) for e in endpoints]
            self.assertIn(("GET", "/api/input/latency"), paths)
            self.assertEqual(len(paths), len(set(paths)), "an endpoint is listed twice")

    def test_usb_host_measures(self) -> None:
        usb = (COMPONENT / "prg32_usb_hid.c").read_text(encoding="utf-8")
        # Both builds define the JSON function: the P4 one and the stub.
        self.assertEqual(usb.count("char *prg32_usb_hid_latency_json(void) {"), 2)
        self.assertIn('{\\"usb_hid\\":false}', usb)
        # Every reader of the input register notes the read.
        self.assertEqual(usb.count("note_read_locked();"), 3)
        for bucket in ("LATENCY_DECODE_BUCKET_US 5u", "LATENCY_READ_BUCKET_US 1000u",
                       "LATENCY_INTERVAL_BUCKET_US 125u"):
            self.assertIn(bucket, usb)

    def test_cli_on_the_p4_only(self) -> None:
        cli = (ROOT / "prg32" / "prg32.py").read_text(encoding="utf-8")
        self.assertEqual(cli.count('"input-latency"'), 1)
        self.assertLess(cli.index('esp32p4_sub.add_parser(\n        "input-latency"'),
                        cli.index("'qemu' Subcommand Menu"))


if __name__ == "__main__":
    unittest.main()
