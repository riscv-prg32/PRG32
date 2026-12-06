"""Wi-Fi, USB host and the USB-UART bridge together on the ESP32-P4 (Phase E
increment 12).

`prg32 esp32p4 connectivity` loads Wi-Fi with screenshots and the UART with
HELLO requests while a person uses a USB device, and checks all three. These
checks cover its arithmetic and checks on made-up readings (each failing
alone), the request loop, and the command's registration. The board run is
in evidence/p4-connectivity-2026-12-06/. See
docs/hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together.
"""

import copy
import unittest
import urllib.error
from pathlib import Path

from prg32.esp32p4 import connectivity as cn

ROOT = Path(__file__).resolve().parents[1]


def histogram(bucket_us: int, buckets: list[list[int]], max_us: int) -> dict:
    count = sum(n for _, n in buckets)
    return {"bucket_us": bucket_us, "count": count, "overflow": 0, "max_us": max_us,
            "total_us": float(count * bucket_us), "buckets": buckets}


def usb(reports: int, changes: int, decode: list[list[int]], disconnects=0, failed=0) -> dict:
    return {"usb_hid": True, "devices": 1, "max_devices": 1, "reports": reports,
            "changes": changes, "connects": 1, "disconnects": disconnects, "ignored": 0,
            "failed": failed, "interfaces": [],
            "decode": histogram(5, decode, 60), "read": histogram(1000, [], 0),
            "interval": histogram(125, [], 0)}


def link(name: str, requests=100, errors=0) -> dict:
    return cn.result(name, [0.01] * requests, requests * 1000, errors,
                     "timed out" if errors else "", 30.0)


def phases() -> tuple[dict, dict]:
    start = usb(10, 2, [[2, 10]])
    middle = usb(10, 2, [[2, 10]])
    end = usb(500, 120, [[2, 400], [3, 100]])
    idle = {"http": link("Wi-Fi screenshots"), "uart": link("UART HELLO"),
            "usb_before": start, "usb_after": middle, "events": 0}
    busy = {"http": link("Wi-Fi screenshots", 80), "uart": link("UART HELLO", 90),
            "usb_before": middle, "usb_after": end, "events": 57}
    return idle, busy


def failing(checks: list[dict]) -> list[str]:
    return [check["name"] for check in checks if not check["ok"]]


class EvaluateTests(unittest.TestCase):
    def test_all_pass(self) -> None:
        idle, busy = phases()
        self.assertEqual(failing(cn.evaluate(idle, busy)), [])

    def test_each_check_fails_alone(self) -> None:
        cases = {
            "idle: Wi-Fi screenshots without errors": lambda i, b: i.update(http=link("Wi-Fi screenshots", errors=1)),
            "busy: UART HELLO without errors": lambda i, b: b.update(uart=link("UART HELLO", errors=2)),
            "busy: Wi-Fi screenshots without errors": lambda i, b: b.update(http=link("Wi-Fi screenshots", requests=0)),
            "no USB disconnects during the run": lambda i, b: b["usb_after"].update(disconnects=1),
            "no USB failed during the run": lambda i, b: b["usb_after"].update(failed=1),
            "busy: USB reports changed the input": lambda i, b: b["usb_after"].update(changes=2),
            "busy: the cartridge read the USB input": lambda i, b: b.update(events=0),
            f"busy: USB decode p95 under {cn.DECODE_P95_LIMIT_US} us":
                lambda i, b: b["usb_after"].update(decode=histogram(5, [[2, 10], [1100, 490]], 6000)),
        }
        for name, change in cases.items():
            idle, busy = copy.deepcopy(phases())
            change(idle, busy)
            self.assertEqual(failing(cn.evaluate(idle, busy)), [name], name)

    def test_result_and_percentile(self) -> None:
        got = cn.result("x", [0.010, 0.020, 0.030, 0.040], 4 * 192054, 0, "", 2.0)
        self.assertEqual((got["requests"], got["per_second"]), (4, 2.0))
        self.assertEqual((got["p50_ms"], got["p95_ms"]), (20.0, 40.0))
        self.assertEqual(got["kbytes_per_second"], round(4 * 192054 / 1024 / 2, 1))
        self.assertIsNone(cn.percentile([], 50))


class LoopTests(unittest.TestCase):
    def test_counts_requests_and_errors(self) -> None:
        calls = iter([10, urllib.error.URLError("down"), 20])

        def call() -> int:
            value = next(calls, None)
            if value is None:
                loop._stop.set()
                return 0
            if isinstance(value, Exception):
                raise value
            return value

        loop = cn.Loop("test", call)
        loop._stop.wait = lambda seconds: None  # no pause after an error in the test
        loop._run()
        self.assertEqual((loop.errors, loop.bytes), (1, 30))
        self.assertEqual(loop.last_error, "<urlopen error down>")


class CommandTests(unittest.TestCase):
    def test_registered_for_the_p4(self) -> None:
        cli = (ROOT / "prg32" / "prg32.py").read_text(encoding="utf-8")
        self.assertIn("add_connectivity_command(esp32p4_sub)", cli)
        self.assertEqual(cli.count("add_connectivity_command("), 1)


if __name__ == "__main__":
    unittest.main()
