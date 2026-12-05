"""Stress a running PRG32's audio engine and check what it cost.

The firmware's stress driver (components/prg32_audio/audio_stress.c) keeps
every voice busy, the scheduled-call queue full, the MOD player at its channel
count, and the buses and mix modes changing, for ``--seconds``, while the audio
task plays as usual. The device reports numbers only; this command checks them
against the limits below, optionally while it loads the board's HTTP server
with screenshot requests (``--load-url``), and exits with 1 when one is not
met (docs/software/audio_engine.md#board-stress-test).

Transports: HTTP (``--url``: POST and GET /api/audio/stress) or the device
protocol (``--port``: the AUDIO_STRESS message, on a board's USB or UART port
or QEMU's socket). The device must not be running a cartridge.
"""

from __future__ import annotations

import argparse
import json
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

from prg32.esp32c6.find_port import resolve_port
from prg32.usb_protocol import ProtocolClient, audio_stress, has_audio_stress, open_stream
from prg32.utilities.logging import *

# The limits a run must meet. The output may never run dry; one buffer may
# take longer than its own time but not longer than the DMA queue that
# absorbs it; the audio task must leave a core most of its time; the engine
# must keep its rate; and neither stack nor heap may run out or leak.
MAX_UNDERRUNS = 0
MAX_CPU_SHARE = 0.80
MAX_RATE_ERROR = 0.005
MIN_STACK_FREE = 512
MAX_HEAP_LOSS = 1024
MIN_TICK_SHARE = 0.90

POLL_SECONDS = 2.0
# How long the board's HTTP server gets to free a load request's buffers.
HEAP_SETTLE_SECONDS = 2.0
# How long past the requested time a run may take to report its end.
END_GRACE_SECONDS = 30.0


def _number(reply: dict, name: str) -> float:
    try:
        return float(reply.get(name, 0) or 0)
    except (TypeError, ValueError):
        return 0.0


def evaluate(reply: dict) -> list[dict]:
    """One row per limit: ``name``, the measured ``value``, the ``limit``, and
    ``ok`` (True, False, or None when it does not apply, as the timing checks
    on QEMU, which has no I2S output). Pure, so the unit tests can call it."""
    qemu = bool(reply.get("qemu", False))
    elapsed_s = _number(reply, "elapsed_us") / 1e6
    rows: list[dict] = []

    def row(name: str, value, limit: str, ok) -> None:
        rows.append({"name": name, "value": value, "limit": limit, "ok": ok})

    state = str(reply.get("state", ""))
    row("state", state, "done", state == "done")

    underruns = int(_number(reply, "underruns"))
    row("underruns", underruns, f"<= {MAX_UNDERRUNS}", None if qemu else underruns <= MAX_UNDERRUNS)

    render_max = int(_number(reply, "render_max_us"))
    queue = int(_number(reply, "queue_us"))
    row("longest buffer us", render_max, f"< queue {queue} us",
        None if qemu else (queue > 0 and render_max < queue))

    cpu = _number(reply, "render_us") / _number(reply, "elapsed_us") if elapsed_s > 0 else 0.0
    row("audio task CPU", round(cpu, 4), f"<= {MAX_CPU_SHARE}", None if qemu else cpu <= MAX_CPU_SHARE)

    engine_rate = _number(reply, "engine_rate")
    rate = _number(reply, "frames") / elapsed_s if elapsed_s > 0 else 0.0
    rate_ok = engine_rate > 0 and abs(rate - engine_rate) <= MAX_RATE_ERROR * engine_rate
    row("engine frames/s", round(rate, 1), f"{engine_rate:g} +/- {MAX_RATE_ERROR:.1%}",
        None if qemu else rate_ok)

    for name, label in (("stack_free", "audio task stack free"), ("driver_stack_free", "driver stack free")):
        value = int(_number(reply, name))
        row(label, value, f">= {MIN_STACK_FREE} bytes", value >= MIN_STACK_FREE)

    # The heap once the run, and any load the host made, have ended: heap_now
    # of a reply read after the load stopped, else the device's heap_after.
    before = int(_number(reply, "heap_before"))
    after = int(_number(reply, "heap_now" if "heap_now" in reply else "heap_after"))
    row("heap after", after, f">= before {before} - {MAX_HEAP_LOSS}", after >= before - MAX_HEAP_LOSS)

    tick_ms = _number(reply, "tick_ms")
    expected = elapsed_s * 1000.0 / tick_ms if tick_ms > 0 else 0.0
    ticks = int(_number(reply, "ticks"))
    row("driver ticks", ticks, f">= {MIN_TICK_SHARE:.0%} of {expected:.0f}",
        expected > 0 and ticks >= MIN_TICK_SHARE * expected)

    # The workload itself: every tick fills the queue until a call is refused.
    # Not every one under load: when the driver is preempted between two of
    # its calls, the audio task may run due calls and free slots meanwhile.
    refused = int(_number(reply, "sched_refused"))
    row("queue kept full", refused, f">= {MIN_TICK_SHARE:.0%} of ticks {ticks}",
        ticks > 0 and refused >= MIN_TICK_SHARE * ticks)
    return rows


def failed(rows: list[dict]) -> list[dict]:
    return [r for r in rows if r["ok"] is False]


class HttpLoad:
    """Fetch /api/screenshot.bmp from the board back to back in a thread, the
    heaviest request its HTTP server serves, until stopped."""

    def __init__(self, url: str) -> None:
        self.endpoint = url.rstrip("/") + "/api/screenshot.bmp"
        self.requests = 0
        self.errors = 0
        self.bytes = 0
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)

    def _run(self) -> None:
        while not self._stop.is_set():
            try:
                with urllib.request.urlopen(self.endpoint, timeout=10) as response:
                    self.bytes += len(response.read())
                self.requests += 1
            except (urllib.error.URLError, OSError):
                self.errors += 1
                self._stop.wait(0.5)

    def start(self) -> "HttpLoad":
        self._thread.start()
        return self

    def stop(self) -> dict:
        self._stop.set()
        self._thread.join(timeout=15)
        return {"url": "<board>/api/screenshot.bmp", "requests": self.requests,
                "errors": self.errors, "bytes": self.bytes}


class _HttpTransport:
    def __init__(self, url: str) -> None:
        self.endpoint = url.rstrip("/") + "/api/audio/stress"

    def _call(self, data: bytes | None) -> dict:
        method = "POST" if data is not None else "GET"
        request = urllib.request.Request(self.endpoint, data=data, method=method,
                                         headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=15) as response:
                reply = json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            if exc.code in (404, 405):
                raise SystemExit("this PRG32 firmware has no audio stress test (firmware before "
                                 "Phase D increment 17)") from exc
            raise SystemExit(f"audio stress test failed: HTTP {exc.code}") from exc
        except urllib.error.URLError as exc:
            raise SystemExit(f"audio stress test failed: {exc}") from exc
        if not reply.get("ok", False):
            raise SystemExit(reply.get("error", "device refused the audio stress test"))
        return reply

    def start(self, seconds: int) -> dict:
        return self._call(json.dumps({"seconds": seconds}).encode())

    def stop(self) -> dict:
        return self._call(json.dumps({"stop": True}).encode())

    def status(self) -> dict:
        return self._call(None)

    def close(self) -> None:
        pass


class _ProtocolTransport:
    def __init__(self, port: str, baud: int, timeout: float) -> None:
        self.client = ProtocolClient(open_stream(port, baud, timeout), timeout)
        if not has_audio_stress(self.client):
            self.client.close()
            raise SystemExit("this PRG32 firmware has no audio stress test "
                             "(firmware before Phase D increment 17, and PRG32-Qt, do not)")

    def start(self, seconds: int) -> dict:
        return audio_stress(self.client, seconds=seconds)

    def stop(self) -> dict:
        return audio_stress(self.client, stop=True)

    def status(self) -> dict:
        return audio_stress(self.client)

    def close(self) -> None:
        self.client.close()


def _progress(reply: dict) -> str:
    elapsed = _number(reply, "elapsed_us") / 1e6
    return (f"  {elapsed:6.1f} s  ticks {int(_number(reply, 'ticks'))}  "
            f"underruns {int(_number(reply, 'underruns'))}  "
            f"longest {int(_number(reply, 'render_max_us'))} us  "
            f"heap min {int(_number(reply, 'heap_min'))}")


def audio_stress_cli(args: argparse.Namespace) -> None:
    seconds = int(args.seconds)
    if getattr(args, "url", None):
        transport = _HttpTransport(args.url)
    else:
        port = resolve_port(getattr(args, "port", None))
        transport = _ProtocolTransport(port, int(args.baud), float(args.timeout))
    load = None
    load_result = None
    try:
        reply = transport.start(seconds)
        log_info(f"target {reply.get('target')}: audio stress run {reply.get('run')} for {seconds} s, "
                 f"{reply.get('voices')} voices, output {reply.get('output_rate')} Hz"
                 + (" (QEMU: timing checks do not apply)" if reply.get("qemu") else ""))
        if getattr(args, "load_url", None):
            load = HttpLoad(args.load_url).start()
            log_info("loading the board's HTTP server with screenshot requests")
        deadline = time.monotonic() + seconds + END_GRACE_SECONDS
        try:
            while reply.get("state") == "running":
                if time.monotonic() > deadline:
                    raise SystemExit("the audio stress run did not end in time")
                time.sleep(POLL_SECONDS)
                reply = transport.status()
                print(_progress(reply), flush=True)
        except KeyboardInterrupt:
            log_info("stopping the audio stress run")
            transport.stop()
            reply = transport.status()
            while reply.get("state") == "running":
                time.sleep(0.5)
                reply = transport.status()
        if load:
            # Read the heap again once the load's last request has ended.
            load_result = load.stop()
            load = None
            time.sleep(HEAP_SETTLE_SECONDS)
            reply = transport.status()
    finally:
        if load:
            load_result = load.stop()
        transport.close()

    rows = evaluate(reply)
    for row in rows:
        mark = {True: "ok", False: "FAILED", None: "n/a"}[row["ok"]]
        print(f"  {row['name']:<22} {row['value']!s:>12}  {row['limit']:<28} {mark}")
    losses = ", ".join(f"{name} {int(_number(reply, name))}" for name in
                       ("stolen", "overridden", "dropped", "sched_late", "sched_refused",
                        "reserve_refused", "stale", "mod_restarts"))
    print(f"  losses: {losses}; {int(_number(reply, 'calls'))} engine calls")
    if load_result:
        print(f"  HTTP load: {load_result['requests']} screenshots, {load_result['errors']} errors")
    if args.out:
        Path(args.out).write_text(json.dumps({"reply": reply, "rows": rows, "http_load": load_result},
                                             indent=2) + "\n")
    bad = failed(rows)
    if bad:
        raise SystemExit("audio stress test: " + ", ".join(r["name"] for r in bad) + " outside the limits")
    log_ok(f"audio stress test: every limit met over {_number(reply, 'elapsed_us') / 1e6:.1f} s")
