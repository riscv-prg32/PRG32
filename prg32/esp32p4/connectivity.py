"""Wi-Fi, USB host and the USB-UART bridge at the same time on the ESP32-P4
(Phase E increment 12).

The plan asks to "verify simultaneous Wi-Fi, BLE, and USB development
connectivity". BLE is not available yet; this command checks the other
three links of the board together, while a cartridge runs:

  Wi-Fi     /api/screenshot.bmp fetched back to back (about 190 KB each), the
            heaviest load the board's HTTP server serves;
  UART      the device protocol's HELLO, one after another, through the
            board's USB-UART bridge (the console shares that UART);
  USB host  a USB HID device (a game controller is best) used by a person,
            measured with the firmware's own counters (/api/input/latency).

It runs the input trace cartridge (tests/input_trace/trace.c), uploaded over
Wi-Fi, in two phases of --seconds each: "idle", with nobody touching the USB
device, then "busy", while the person uses it. Each phase counts HTTP and
protocol requests, their errors and times, and the Wi-Fi throughput. At the
end the cartridge's save, which counts every input change it read, is read
over Wi-Fi and listed over the UART: the USB input reached the cartridge
and both links can reach the result.

It fails on any HTTP or protocol error, a USB disconnection or failed open
during the run, no USB input in the busy phase, a decode p95 of 5 ms or more
(the plan's USB target), or a cartridge that read no input in the busy phase.
The throughput of the two phases is reported, not judged: the plan sets no
limit for it. See docs/hardware/usb_keyboard_mouse.md#wi-fi-and-usb-together.
"""

from __future__ import annotations

import argparse
import json
import threading
import time
import urllib.error
import urllib.request
from typing import Callable

from prg32 import input_trace as it
from prg32.esp32p4.input_latency import DECODE_P95_LIMIT_US, fetch, summarize

DEFAULT_SECONDS = 30.0
SCREENSHOT = "/api/screenshot.bmp"


def percentile(values: list[float], percent: float) -> float | None:
    """The nearest-rank percentile of the values, None when there are none."""
    if not values:
        return None
    ordered = sorted(values)
    rank = max(1, -(-len(ordered) * percent // 100))
    return ordered[int(rank) - 1]


class Loop:
    """Call one request again and again in a thread, timing each; stop()
    returns the counts."""

    def __init__(self, name: str, call: Callable[[], int], clock=time.monotonic) -> None:
        self.name = name
        self.call = call
        self.clock = clock
        self.times: list[float] = []
        self.bytes = 0
        self.errors = 0
        self.last_error = ""
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._started = 0.0

    def _run(self) -> None:
        while not self._stop.is_set():
            begin = self.clock()
            try:
                self.bytes += int(self.call() or 0)
                self.times.append(self.clock() - begin)
            except (SystemExit, urllib.error.URLError, OSError, ValueError) as exc:
                self.errors += 1
                self.last_error = str(exc)
                self._stop.wait(0.5)

    def start(self) -> "Loop":
        self._started = self.clock()
        self._thread.start()
        return self

    def stop(self) -> dict:
        self._stop.set()
        self._thread.join(timeout=30)
        seconds = max(self.clock() - self._started, 1e-9)
        return result(self.name, self.times, self.bytes, self.errors, self.last_error, seconds)


def result(name: str, times: list[float], size: int, errors: int, last_error: str,
           seconds: float) -> dict:
    p50 = percentile(times, 50)
    p95 = percentile(times, 95)
    return {
        "name": name,
        "requests": len(times),
        "errors": errors,
        "last_error": last_error,
        "seconds": round(seconds, 1),
        "per_second": round(len(times) / seconds, 2),
        "kbytes_per_second": round(size / 1024 / seconds, 1),
        "p50_ms": None if p50 is None else round(p50 * 1000, 1),
        "p95_ms": None if p95 is None else round(p95 * 1000, 1),
    }


def evaluate(idle: dict, busy: dict) -> list[dict]:
    """The checks over both phases. Each phase holds "http" and "uart"
    results, the USB "before"/"after" readings, and "events" (the input
    changes the cartridge saw in it)."""
    checks = []
    for phase_name, phase in (("idle", idle), ("busy", busy)):
        for link in ("http", "uart"):
            got = phase[link]
            checks.append({"name": f"{phase_name}: {got['name']} without errors",
                           "ok": got["errors"] == 0 and got["requests"] > 0,
                           "detail": f"{got['requests']} requests, {got['errors']} errors"
                                     + (f" ({got['last_error']})" if got["errors"] else "")})
    first, last = idle["usb_before"], busy["usb_after"]
    for counter in ("disconnects", "failed"):
        change = int(last.get(counter, 0)) - int(first.get(counter, 0))
        checks.append({"name": f"no USB {counter} during the run", "ok": change == 0,
                       "detail": f"{change}"})
    window = summarize(busy["usb_before"], busy["usb_after"], 1)
    checks.append({"name": "busy: USB reports changed the input", "ok": window["changes"] > 0,
                   "detail": f"{window['changes']} of {window['reports']} reports"})
    p95 = window["decode"]["p95_us"]
    checks.append({"name": f"busy: USB decode p95 under {DECODE_P95_LIMIT_US} us",
                   "ok": window["decode"]["count"] > 0 and p95 is not None
                         and p95 < DECODE_P95_LIMIT_US,
                   "detail": f"p95 {p95} us, read p50 {window['read']['p50_us']} us"})
    checks.append({"name": "busy: the cartridge read the USB input", "ok": busy["events"] > 0,
                   "detail": f"{busy['events']} input changes (idle: {idle['events']})"})
    return checks


def _fetch_bytes(url: str, path: str, timeout: float) -> int:
    with urllib.request.urlopen(url + path, timeout=timeout) as reply:
        return len(reply.read())


def connectivity_cli(args: argparse.Namespace) -> None:
    from prg32.esp32c6.find_port import resolve_port
    from prg32.save.prg32sav import unpack
    from prg32.usb_protocol import ProtocolClient, hello, open_stream, save_list
    from prg32.utilities.logging import log_info, log_ok

    url = args.url.rstrip("/")
    timeout = float(args.timeout)
    seconds = float(args.seconds)
    status = fetch(url, timeout)
    if not status.get("usb_hid"):
        raise SystemExit("this firmware has no USB HID host (ESP32-P4 with CONFIG_PRG32_USB_HID only)")
    if int(status.get("devices", 0)) == 0:
        raise SystemExit("plug a USB HID device (a game controller is best) into the board first")

    transport = it.HttpTransport(url, timeout)
    transport.prepare()
    cartridge = args.cartridge or it.build_trace_cartridge(
        it.ROOT / "build" / "input-trace" / "input-trace.prg32")
    log_info(f"uploading the input trace cartridge over Wi-Fi to {args.slot} "
             "(it replaces that slot's cartridge)")
    transport.delete_save()
    transport.upload_and_run(open(cartridge, "rb").read(), args.slot)
    it._wait_started(transport, 15.0)

    client = ProtocolClient(open_stream(resolve_port(args.port), int(args.baud), timeout), timeout)
    lock = threading.Lock()

    def uart_hello() -> int:
        with lock:
            hello(client)
        return 0

    def events_seen() -> int:
        return it.parse_record(unpack(transport.export_save()).payload).events_seen

    def phase(name: str) -> dict:
        before = fetch(url, timeout)
        seen = events_seen()
        loops = [Loop("Wi-Fi screenshots", lambda: _fetch_bytes(url, SCREENSHOT, 30.0)).start(),
                 Loop("UART HELLO", uart_hello).start()]
        time.sleep(seconds)
        http, uart = (loop.stop() for loop in loops)
        after = fetch(url, timeout)
        return {"http": http, "uart": uart, "usb_before": before, "usb_after": after,
                "events": events_seen() - seen}

    try:
        hello(client)
        log_info(f"idle phase, {seconds:g} s: do not touch the USB device")
        idle = phase("idle")
        log_info("now use the USB device: press buttons and move the stick until told to stop")
        start = int(fetch(url, timeout).get("changes", 0))
        deadline = time.monotonic() + float(args.wait)
        while int(fetch(url, timeout).get("changes", 0)) == start:
            if time.monotonic() > deadline:
                raise SystemExit(f"no USB input within {args.wait:g} s")
            time.sleep(0.3)
        log_info(f"busy phase, {seconds:g} s: keep using it")
        busy = phase("busy")
        log_info("stop using the USB device")
        record = it.parse_record(unpack(transport.export_save()).payload)
        with lock:
            listed = [s for s in save_list(client, it.APP_ID).get("saves", [])
                      if s.get("app") == it.APP_ID]
    finally:
        client.close()
        if not args.keep_save:
            try:
                transport.delete_save()
            except SystemExit:
                pass

    checks = evaluate(idle, busy)
    checks.append({"name": "the cartridge's save listed over the UART", "ok": bool(listed),
                   "detail": f"{len(listed)} save(s), {record.events_seen} events over Wi-Fi"})
    window = summarize(busy["usb_before"], busy["usb_after"], 1)
    report = {"idle": {k: idle[k] for k in ("http", "uart", "events")},
              "busy": {k: busy[k] for k in ("http", "uart", "events")},
              "usb_busy": window, "checks": checks}
    for name in ("idle", "busy"):
        for link in ("http", "uart"):
            got = report[name][link]
            print(f"{name:4} {got['name']:18} {got['requests']:5} requests  {got['errors']} errors  "
                  f"{got['per_second']:6} /s  {got['kbytes_per_second']:7} KB/s  "
                  f"p50 {got['p50_ms']} ms  p95 {got['p95_ms']} ms")
    for check in checks:
        print(f"{'PASS' if check['ok'] else 'FAIL'}  {check['name']}: {check['detail']}")
    if args.out:
        with open(args.out, "w", encoding="utf-8") as handle:
            json.dump(report, handle, indent=2)
            handle.write("\n")
    if not all(check["ok"] for check in checks):
        raise SystemExit("connectivity FAILED")
    log_ok("Wi-Fi, the USB-UART bridge and the USB host worked together")


def add_connectivity_command(subparsers) -> argparse.ArgumentParser:
    p = subparsers.add_parser(
        "connectivity",
        help="load Wi-Fi and the USB-UART bridge while you use a USB device, "
             "and check that all three keep working")
    p.add_argument("--url", required=True, help="Device HTTP URL")
    p.add_argument("--port", required=True, help="The board's USB-UART bridge")
    p.add_argument("--slot", default="cart7",
                   help="Slot for the input trace cartridge (overwritten; default cart7)")
    p.add_argument("--seconds", type=float, default=DEFAULT_SECONDS,
                   help=f"Length of each phase (default {DEFAULT_SECONDS:g})")
    p.add_argument("--wait", type=float, default=300.0,
                   help="How long to wait for USB input before the busy phase (default 300)")
    p.add_argument("--cartridge", help="An input trace cartridge already built")
    p.add_argument("--keep-save", action="store_true", help="Keep the cartridge's save")
    p.add_argument("--out", help="Also write the results as JSON to this file")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="HTTP and protocol timeout")
    p.set_defaults(func=connectivity_cli)
    return p
