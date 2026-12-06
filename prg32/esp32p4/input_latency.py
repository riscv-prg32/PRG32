"""USB input latency on the ESP32-P4: read GET /api/input/latency twice and
report what happened in between.

The firmware keeps three histograms of its USB HID input since boot
(docs/hardware/usb_keyboard_mouse.md#input-latency):

  decode    a report's decode and publication, from the moment the HID
            driver hands it to PRG32 until the readers can see its state;
  read      from a report that changed the input register until the
            runtime read it (a cartridge or menu calling prg32_input_read());
  interval  between two reports of the same interface.

This command reads them, waits while the user presses buttons and moves the
devices, reads them again, and works out the counts, p50, p95, p99, and the
largest time of the window from the difference, at bucket resolution. It
checks the plan's report-to-logical target (decode p95 under 5 ms) and that
enough HID interfaces were open at once, and exits with 1 when a check
fails. The USB polling interval before the driver hands over a report is
not measured; the interval histogram shows how often reports came.
"""

from __future__ import annotations

import argparse
import json
import time
import urllib.error
import urllib.request

from prg32.utilities.logging import *

HISTOGRAMS = ("decode", "read", "interval")
DECODE_P95_LIMIT_US = 5000  # unified platform plan, Phase E: USB < 5 ms
DEFAULT_SECONDS = 30.0
DEFAULT_MIN_INTERFACES = 3


def fetch(url: str, timeout: float = 10.0) -> dict:
    """GET /api/input/latency from a device URL."""
    request = urllib.request.Request(url.rstrip("/") + "/api/input/latency",
                                     headers={"Accept": "application/json"})
    with urllib.request.urlopen(request, timeout=timeout) as reply:
        return json.loads(reply.read().decode("utf-8"))


def _buckets(histogram: dict) -> dict[int, int]:
    return {int(index): int(count) for index, count in histogram.get("buckets", [])}


def window(before: dict, after: dict) -> dict:
    """The histogram of the times added between two readings of one histogram."""
    old = _buckets(before)
    new = _buckets(after)
    buckets = {i: new[i] - old.get(i, 0) for i in new if new[i] - old.get(i, 0) > 0}
    return {
        "bucket_us": int(after["bucket_us"]),
        "count": int(after["count"]) - int(before["count"]),
        "overflow": int(after["overflow"]) - int(before["overflow"]),
        "total_us": float(after["total_us"]) - float(before["total_us"]),
        "buckets": buckets,
        # The readings keep the largest time since boot only: a new maximum
        # belongs to the window, an unchanged one may not.
        "max_since_boot_us": int(after["max_us"]),
        "max_is_new": int(after["max_us"]) > int(before["max_us"]),
    }


def percentile(hist: dict, percent: float) -> int | None:
    """Upper edge of the bucket holding the percent-th time (the firmware's
    rule), None when it falls in the overflow or the window is empty."""
    count = hist["count"]
    if count <= 0:
        return 0
    rank = max(1, -(-count * percent // 100))
    seen = 0
    for index in sorted(hist["buckets"]):
        seen += hist["buckets"][index]
        if seen >= rank:
            return (index + 1) * hist["bucket_us"] - 1
    return None


def largest(hist: dict) -> int | None:
    """Upper edge of the highest bucket used in the window, or the maximum
    since boot when it is new or the window overflowed; None if empty."""
    if hist["max_is_new"]:
        return hist["max_since_boot_us"]
    if hist["overflow"] > 0:
        return None
    if not hist["buckets"]:
        return None
    return (max(hist["buckets"]) + 1) * hist["bucket_us"] - 1


def summarize(before: dict, after: dict, min_interfaces: int) -> dict:
    """The window's numbers and the checks."""
    if not after.get("usb_hid"):
        raise SystemExit("this device has no USB HID input (only the ESP32-P4 firmware has it)")
    result: dict = {
        "reports": int(after["reports"]) - int(before["reports"]),
        "changes": int(after["changes"]) - int(before["changes"]),
        "interfaces_now": int(after["devices"]),
        "interfaces_max_since_boot": int(after["max_devices"]),
    }
    for name in HISTOGRAMS:
        hist = window(before[name], after[name])
        result[name] = {
            "count": hist["count"],
            "overflow": hist["overflow"],
            "bucket_us": hist["bucket_us"],
            "mean_us": round(hist["total_us"] / hist["count"], 1) if hist["count"] else 0,
            "p50_us": percentile(hist, 50),
            "p95_us": percentile(hist, 95),
            "p99_us": percentile(hist, 99),
            "max_us": largest(hist),
        }
    decode_p95 = result["decode"]["p95_us"]
    result["checks"] = [
        {"name": "reports changed the input", "ok": result["changes"] > 0,
         "detail": f"{result['changes']} of {result['reports']} reports"},
        {"name": f"decode p95 under {DECODE_P95_LIMIT_US} us",
         "ok": (result["decode"]["count"] > 0 and decode_p95 is not None
                and decode_p95 < DECODE_P95_LIMIT_US),
         "detail": f"p95 {decode_p95} us (bucket {result['decode']['bucket_us']} us)"},
        {"name": f"at least {min_interfaces} HID interfaces open at once",
         "ok": result["interfaces_max_since_boot"] >= min_interfaces,
         "detail": f"{result['interfaces_max_since_boot']} since boot, {result['interfaces_now']} now"},
    ]
    return result


def _line(name: str, hist: dict) -> str:
    def show(value):
        if hist["count"] == 0:
            return "-"
        return "over range" if value is None else f"{value}"
    return (f"{name:9s} n={hist['count']:<6d} mean {hist['mean_us']} us  p50 {show(hist['p50_us'])}  "
            f"p95 {show(hist['p95_us'])}  p99 {show(hist['p99_us'])}  max {show(hist['max_us'])} us"
            f"  (bucket {hist['bucket_us']} us, over range {hist['overflow']})")


def input_latency_cli(args: argparse.Namespace) -> None:
    seconds = float(args.seconds)
    if seconds <= 0:
        raise SystemExit("--seconds must be positive")
    try:
        before = fetch(args.url)
    except urllib.error.HTTPError as exc:
        raise SystemExit(f"input latency: HTTP {exc.code}: firmware before Phase E increment 4 "
                         "has no /api/input/latency") from exc
    except urllib.error.URLError as exc:
        raise SystemExit(f"input latency: cannot reach the device: {exc}") from exc
    if not before.get("usb_hid"):
        raise SystemExit("this device has no USB HID input (only the ESP32-P4 firmware has it)")
    log_info(f"input latency: {before['devices']} HID interface(s) open. Press buttons and keys "
             f"and move the mice for the next {seconds:g} s.")
    time.sleep(seconds)
    after = fetch(args.url)
    result = summarize(before, after, int(args.min_interfaces))
    print(f"reports {result['reports']}, changing the input {result['changes']}; HID interfaces "
          f"now {result['interfaces_now']}, at most {result['interfaces_max_since_boot']} since boot")
    for name in HISTOGRAMS:
        print(_line(name, result[name]))
    failed = 0
    for check in result["checks"]:
        print(f"{'PASS' if check['ok'] else 'FAIL'}  {check['name']}: {check['detail']}")
        failed += 0 if check["ok"] else 1
    if args.out:
        with open(args.out, "w", encoding="utf-8") as out:
            json.dump({"before": before, "after": after, "result": result}, out, indent=2)
    if failed:
        raise SystemExit(1)
