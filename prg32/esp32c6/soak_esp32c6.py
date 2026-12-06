"""Soak test: run a stored cartridge on a board for a long time with graphics,
audio, network and input at once, and check it held up.

The board plays a cartridge from one of its slots (MODDemo by default: the
8-channel MOD song through the audio engine, and a screen redrawn every
frame). Meanwhile this command presses controller keys over ``POST /api/key``
every few seconds, fetches ``/api/screenshot.bmp`` back to back to load the
board's HTTP server and network, and polls ``/api/runtime``. It logs every
poll and, at the end, checks the limits below; it exits with 1 when one is
not met (docs/software/audio_engine.md#board-soak-test).

Selecting a stored slot loads it; no slot is written or erased. The cartridge
keeps running after the soak.
"""

from __future__ import annotations

import argparse
import json
import statistics
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

from prg32.esp32c6.audio_stress_esp32c6 import HttpLoad
from prg32.utilities.logging import *

DEFAULT_CARTRIDGE = "MODDemo"
# MODDemo stops its song on A, so the default keys leave A out: START plays
# the song from the beginning, and the others reach the cartridge's input
# read without changing what it plays.
DEFAULT_KEYS = ("START", "LEFT", "RIGHT", "UP", "DOWN", "B")
DEFAULT_KEY_INTERVAL = 3.0
DEFAULT_POLL = 10.0
# Time for the cartridge to load and start its music before the first sample.
SETTLE_SECONDS = 5.0
# Time for the board's HTTP server to free the last load request's buffers.
HEAP_SETTLE_SECONDS = 2.0

# The limits. The audio output may never run dry; the engine must keep its
# rate; the main loop must never stall (no window without frames, none
# under half the run's median frame rate); the heap must neither leak nor run
# low; the board must not restart; and every key and nearly every request
# must get through.
MAX_UNDERRUNS = 0
MAX_RATE_ERROR = 0.005
MIN_FPS_SHARE = 0.5
MAX_HEAP_LOSS = 4096
MIN_HEAP_FREE = 8192
MAX_ERROR_SHARE = 0.05
MAX_POLL_GAP_S = 60.0


def _number(sample: dict, *path: str) -> float:
    value = sample
    for name in path:
        if not isinstance(value, dict):
            return 0.0
        value = value.get(name)
    try:
        return float(value or 0)
    except (TypeError, ValueError):
        return 0.0


def windows(samples: list[dict]) -> list[dict]:
    """Frame rate, engine rate and new underruns between consecutive polls."""
    rows = []
    for before, after in zip(samples, samples[1:]):
        seconds = (_number(after, "uptime_ms") - _number(before, "uptime_ms")) / 1000.0
        if seconds <= 0:
            rows.append({"seconds": seconds, "fps": 0.0, "engine_rate": 0.0, "underruns": 0})
            continue
        rows.append({
            "seconds": round(seconds, 3),
            "fps": round((_number(after, "diag", "frame_count") - _number(before, "diag", "frame_count"))
                         / seconds, 2),
            "engine_rate": round((_number(after, "audio", "engine_frames")
                                  - _number(before, "audio", "engine_frames")) / seconds, 1),
            "underruns": int(_number(after, "audio", "underruns") - _number(before, "audio", "underruns")),
        })
    return rows


def evaluate(samples: list[dict], *, minutes: float, cartridge: str, polls_failed: int = 0,
             heap_end: float | None = None, keys: dict | None = None,
             load: dict | None = None) -> list[dict]:
    """One row per limit: ``name``, measured ``value``, ``limit``, ``ok``
    (True, False, or None when it does not apply). ``samples`` are the
    /api/runtime replies in order, the first one taken after the cartridge
    settled. Pure, so the unit tests can call it."""
    rows: list[dict] = []

    def row(name: str, value, limit: str, ok) -> None:
        rows.append({"name": name, "value": value, "limit": limit, "ok": ok})

    first = samples[0] if samples else {}
    last = samples[-1] if samples else {}
    span_s = (_number(last, "uptime_ms") - _number(first, "uptime_ms")) / 1000.0
    row("run time s", round(span_s, 1), f">= {minutes * 60:.0f}", span_s >= minutes * 60 - 1)

    uptimes = [_number(s, "uptime_ms") for s in samples]
    frames = [_number(s, "diag", "frame_count") for s in samples]
    restarted = any(b <= a for a, b in zip(uptimes, uptimes[1:])) or \
        any(b < a for a, b in zip(frames, frames[1:]))
    # Since Phase F increment 14 the firmware also reports why it last
    # started: name it, so that a restart says watchdog, panic or brownout.
    reasons = [str(b["reset_reason"]) for a, b in zip(samples, samples[1:])
               if "reset_reason" in b and _number(b, "uptime_ms") <= _number(a, "uptime_ms")]
    value = "none"
    if restarted:
        value = "restarted" + (f" (last reset {reasons[-1]})" if reasons else "")
    row("no restart", value, "uptime and frames always grow", bool(samples) and not restarted)

    names = {str(s.get("cart", {}).get("name", "")) for s in samples}
    loaded = bool(samples) and all(s.get("cart", {}).get("loaded") for s in samples)
    generations = {_number(s, "cart", "generation") for s in samples}
    row("cartridge ran throughout", ",".join(sorted(names)) or "-",
        f"{cartridge}, loaded, one generation",
        loaded and names == {cartridge} and len(generations) == 1)

    qemu = bool(first.get("qemu", False))
    underruns = int(_number(last, "audio", "underruns") - _number(first, "audio", "underruns"))
    row("underruns", underruns, f"<= {MAX_UNDERRUNS}", None if qemu else underruns <= MAX_UNDERRUNS)

    engine_rate = _number(first, "audio", "engine_rate")
    rate = ((_number(last, "audio", "engine_frames") - _number(first, "audio", "engine_frames")) / span_s
            if span_s > 0 else 0.0)
    rate_ok = engine_rate > 0 and abs(rate - engine_rate) <= MAX_RATE_ERROR * engine_rate
    row("engine frames/s", round(rate, 1), f"{engine_rate:g} +/- {MAX_RATE_ERROR:.1%}",
        None if qemu else rate_ok)
    running = bool(samples) and all(s.get("audio", {}).get("running") for s in samples)
    row("audio running", running, "every poll", running)

    fps = [w["fps"] for w in windows(samples)]
    median = statistics.median(fps) if fps else 0.0
    lowest = min(fps) if fps else 0.0
    row("lowest frames/s", lowest, f">= {MIN_FPS_SHARE:.0%} of median {median:g}",
        bool(fps) and median > 0 and lowest >= MIN_FPS_SHARE * median)

    heap_start = _number(first, "heap_free")
    heap_last = heap_end if heap_end is not None else _number(last, "heap_free")
    row("heap after", int(heap_last), f">= start {int(heap_start)} - {MAX_HEAP_LOSS}",
        bool(samples) and heap_last >= heap_start - MAX_HEAP_LOSS)
    heap_min = int(_number(last, "heap_min"))
    row("heap minimum", heap_min, f">= {MIN_HEAP_FREE}", heap_min >= MIN_HEAP_FREE)

    gaps = [(b - a) / 1000.0 for a, b in zip(uptimes, uptimes[1:])]
    total = len(samples) + polls_failed
    row("polls", f"{len(samples)} ok, {polls_failed} failed",
        f"failed <= {MAX_ERROR_SHARE:.0%}, gap <= {MAX_POLL_GAP_S:.0f} s",
        total > 1 and polls_failed <= MAX_ERROR_SHARE * total
        and (max(gaps) if gaps else 0.0) <= MAX_POLL_GAP_S)

    if keys is None:
        row("keys", "-", "every press accepted", None)
    else:
        row("keys", f"{keys['accepted']} accepted, {keys['errors']} failed", "every press accepted",
            keys["accepted"] > 0 and keys["errors"] == 0)

    if load is None:
        row("HTTP load", "-", f"errors <= {MAX_ERROR_SHARE:.0%}", None)
    else:
        requests, errors = load["requests"], load["errors"]
        row("HTTP load", f"{requests} screenshots, {errors} errors",
            f"errors <= {MAX_ERROR_SHARE:.0%}, >= 1 per minute",
            requests >= minutes and errors <= MAX_ERROR_SHARE * (requests + errors))
    return rows


def failed(rows) -> list[dict]:
    return [r for r in rows if r["ok"] is False]


class _Board:
    def __init__(self, url: str) -> None:
        self.url = url.rstrip("/")

    def _request(self, path: str, data: bytes | None = None, timeout: float = 15.0):
        request = urllib.request.Request(self.url + path, data=data,
                                         method="POST" if data is not None else "GET",
                                         headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return json.loads(response.read().decode("utf-8"))

    def runtime(self) -> dict:
        return self._request("/api/runtime")

    def games(self) -> list[dict]:
        return self._request("/api/games")

    def select(self, slot: str) -> dict:
        return self._request("/api/games/select?" + urllib.parse.urlencode({"slot": slot}), b"")

    def stress(self) -> dict:
        return self._request("/api/audio/stress")

    def key(self, name: str, hold_ms: int) -> dict:
        return self._request("/api/key", json.dumps({"action": "press", "keys": [name],
                                                     "hold_ms": hold_ms}).encode())


class KeyPresser:
    """Press the keys in turn, one every ``interval`` seconds, in a thread."""

    def __init__(self, board: _Board, keys: list[str], interval: float, hold_ms: int) -> None:
        self.board, self.keys, self.interval, self.hold_ms = board, keys, interval, hold_ms
        self.accepted = 0
        self.errors = 0
        self.last_error = ""
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)

    def _run(self) -> None:
        index = 0
        while not self._stop.wait(self.interval):
            name = self.keys[index % len(self.keys)]
            index += 1
            try:
                reply = self.board.key(name, self.hold_ms)
                if reply.get("ok"):
                    self.accepted += 1
                else:
                    self.errors += 1
                    self.last_error = str(reply)
            except (urllib.error.URLError, OSError, ValueError) as exc:
                self.errors += 1
                self.last_error = str(exc)

    def start(self) -> "KeyPresser":
        self._thread.start()
        return self

    def stop(self) -> dict:
        self._stop.set()
        self._thread.join(timeout=20)
        return {"keys": self.keys, "interval_s": self.interval, "hold_ms": self.hold_ms,
                "accepted": self.accepted, "errors": self.errors, "last_error": self.last_error}


def _find_slot(board: _Board, cartridge: str) -> str:
    for game in board.games():
        if game.get("stored") and game.get("name") == cartridge:
            return str(game["slot"])
    raise SystemExit(f"no slot on the board holds {cartridge!r}: store it first, "
                     "or name another with --cartridge")


def soak_cli(args: argparse.Namespace) -> None:
    board = _Board(args.url)
    minutes = float(args.minutes)
    if minutes <= 0:
        raise SystemExit("--minutes must be positive")
    keys = [k.strip().upper() for k in args.keys.split(",") if k.strip()] if args.keys else []
    try:
        if board.stress().get("state") == "running":
            raise SystemExit("an audio stress run is active on the board: stop it first")
    except urllib.error.HTTPError:
        pass  # firmware before increment 17: no stress test to collide with
    except urllib.error.URLError as exc:
        raise SystemExit(f"soak test: cannot reach the board: {exc}") from exc
    slot = args.slot or _find_slot(board, args.cartridge)
    try:
        board.select(slot)
    except urllib.error.HTTPError as exc:
        raise SystemExit(f"soak test: the board refused to run {slot}: HTTP {exc.code} "
                         f"{exc.read().decode('utf-8', 'replace')}") from exc
    time.sleep(SETTLE_SECONDS)
    first = board.runtime()
    cartridge = str(first.get("cart", {}).get("name", ""))
    if "uptime_ms" not in first:
        raise SystemExit("this PRG32 firmware reports no uptime or heap in /api/runtime "
                         "(firmware before Phase D increment 18)")
    log_info(f"soak: {cartridge} from {slot} for {minutes:g} min; keys {','.join(keys) or 'none'} "
             f"every {args.key_interval:g} s; HTTP load {'off' if args.no_load else 'on'}")

    samples = [first]
    polls_failed = 0
    presser = KeyPresser(board, keys, float(args.key_interval), int(args.hold_ms)).start() if keys else None
    load = None if args.no_load else HttpLoad(args.url).start()
    log_file = open(args.log, "w", encoding="utf-8") if args.log else None
    if log_file:
        log_file.write(json.dumps(first) + "\n")
    deadline = time.monotonic() + minutes * 60
    key_result = load_result = None
    heap_end = None
    try:
        while time.monotonic() < deadline:
            time.sleep(min(float(args.poll), max(0.0, deadline - time.monotonic())))
            try:
                sample = board.runtime()
            except (urllib.error.URLError, OSError, ValueError) as exc:
                polls_failed += 1
                log_error(f"  poll failed: {exc}")
                continue
            samples.append(sample)
            if log_file:
                log_file.write(json.dumps(sample) + "\n")
                log_file.flush()
            w = windows(samples[-2:])[0]
            print(f"  {(_number(sample, 'uptime_ms') - _number(first, 'uptime_ms')) / 60000:6.1f} min  "
                  f"{w['fps']:6.2f} frames/s  underruns +{w['underruns']}  "
                  f"heap {int(_number(sample, 'heap_free'))} (min {int(_number(sample, 'heap_min'))})",
                  flush=True)
    except KeyboardInterrupt:
        log_error("soak interrupted: checking what ran")
    finally:
        if presser:
            key_result = presser.stop()
        if load:
            load_result = load.stop()
        if log_file:
            log_file.close()
    if load_result is not None:
        # The heap once the last screenshot request has ended.
        time.sleep(HEAP_SETTLE_SECONDS)
        try:
            heap_end = _number(board.runtime(), "heap_free")
        except (urllib.error.URLError, OSError, ValueError):
            heap_end = None

    rows = evaluate(samples, minutes=minutes, cartridge=cartridge, polls_failed=polls_failed,
                    heap_end=heap_end, keys=key_result, load=load_result)
    for r in rows:
        mark = {True: "ok", False: "FAILED", None: "n/a"}[r["ok"]]
        print(f"  {r['name']:<26} {str(r['value']):>28}  {r['limit']:<40} {mark}")
    if args.out:
        fps = [w["fps"] for w in windows(samples)]
        summary = {
            "cartridge": cartridge, "slot": slot, "minutes": minutes,
            "first": first, "last": samples[-1], "heap_end": heap_end,
            "fps": {"median": statistics.median(fps) if fps else 0, "min": min(fps) if fps else 0,
                    "max": max(fps) if fps else 0},
            "polls_failed": polls_failed, "keys": key_result, "http_load": load_result, "rows": rows,
        }
        Path(args.out).write_text(json.dumps(summary, indent=2) + "\n")
    bad = failed(rows)
    if bad:
        raise SystemExit("soak test: " + ", ".join(r["name"] for r in bad) + " outside the limits")
    log_ok(f"soak test: every limit met over {minutes:g} min")
