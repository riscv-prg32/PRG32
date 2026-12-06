"""Audio while the save store compacts (Phase F increment 4).

``prg32 <esp32c6|esp32p4> save-audio --url http://<board>`` checks the plan's
rule that saving never blocks the real-time audio task
(docs/software/save_abi.md, "Audio During a Compaction"). A compaction erases
a 256 KiB bank; while the flash erases or programs, code and data in flash
cannot be read, so the audio task, the I2S interrupt and everything else
outside internal RAM wait. The DMA keeps playing the buffers already queued
(about 23 ms); a longer stall plays old sound again, heard as a buzz.

The test reads the audio output counters of ``/api/runtime``
(``output_starved``, ``output_starved_us``, ``underruns``; see
docs/software/audio_engine.md, "Output Gaps") around:

1. an idle window of ``--idle`` seconds, the baseline;
2. every write of test saves (the applications and payloads of
   ``save-faults``, slots 0 to 2, 16 KiB each) until the store has compacted
   ``--compactions`` times, each write classed as a plain commit or a
   compacting one by the store counters of ``/api/saves``;

then deletes the test saves and checks that every other application's save
is unchanged. It passes when no window counted an underrun (Phase F
increment 8): since increment 5 the underrun interrupt runs during flash
operations and counts every buffer played again. The late writes of the
sound-end counter are reported as notes, not failures, because under load
it also counts writes that were not late (increment 7). ``--stress`` runs
the firmware's audio stress test meanwhile (every voice busy; refused while a
cartridge runs), so the audio task also has the most rendering to do.
``--cartridge NAME`` (or ``--slot cartN``) instead runs a stored cartridge
(Phase F increment 7), as ``soak`` does: selecting a slot loads it and writes
none. The test then also checks that the cartridge stayed loaded (one
generation) and that its MOD song, if one plays, moved on; the cartridge keeps
running afterwards.

HTTP only: the counters are in ``/api/runtime``, and the saves move over the
same connection. No reset, no cartridge slot written.
"""

from __future__ import annotations

import argparse
import json
import time
import urllib.error
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

from prg32.esp32c6.save_faults_esp32c6 import Board, SaveFaultTest, TEST_APPS
from prg32.save.transfer import HttpSaves
from prg32.utilities.logging import *

DEFAULT_COMPACTIONS = 3
DEFAULT_IDLE_S = 5.0
STRESS_SECONDS = 600            # the stress test's longest run; stopped at the end
GAP_FIELDS = ("output_gap_max_us", "output_starved", "output_starved_us")
COUNTERS = ("underruns", "output_buffers", "output_starved", "output_starved_us")


def audio_delta(before: dict, after: dict) -> dict:
    """What the output counters say about the time between two reads."""
    delta = {name: int(after[name]) - int(before[name]) for name in COUNTERS}
    delta["engine_frames"] = int(after["engine_frames"]) - int(before["engine_frames"])
    delta["gap_max_us"] = int(after["output_gap_max_us"])   # since the output started
    return delta


@dataclass
class SaveAudioTest:
    faults: SaveFaultTest                   # its test saves, writes and checks
    audio: Callable[[], dict]               # the "audio" object of /api/runtime
    compactions: int = DEFAULT_COMPACTIONS
    idle_s: float = DEFAULT_IDLE_S
    sleep: Callable[[float], None] = time.sleep
    log: Callable[[str], None] = print
    # The "cart" object and the audio "mod_position" of /api/runtime, when a
    # cartridge runs during the test (increment 7).
    cartridge: Callable[[], dict] | None = None
    record: dict = field(default_factory=dict)

    def window(self, kind: str, action: Callable[[], dict | None]) -> dict:
        """Read the counters, do something, read them again."""
        before = self.audio()
        start = time.monotonic()
        extra = action() or {}
        elapsed = time.monotonic() - start
        after = self.audio()
        entry = {"kind": kind, "host_s": round(elapsed, 4), **extra, **audio_delta(before, after)}
        if any(entry[name] < 0 for name in COUNTERS):
            entry["restarted"] = True    # the output started again: the counters went back to 0
        self.record["windows"].append(entry)
        return entry

    def write(self, key: tuple[int, int]) -> dict:
        _, before, after = self.faults.write(key)
        compacted = int(after["compactions"]) > int(before["compactions"])
        extra = {"slot": f"{TEST_APPS[key[0]]}:{key[1]}", "append_us": after["append_last_us"]}
        if compacted:
            extra.update(compact_us=after["compact_last_us"], erase_us=after["erase_last_us"],
                         copied=after["copied_last"])
        return extra

    def run(self) -> dict:
        first = self.audio()
        missing = [name for name in GAP_FIELDS if name not in first]
        if missing:
            raise SystemExit("this firmware reports no output gaps in /api/runtime "
                             "(save-audio needs Phase F increment 4 firmware)")
        if not first.get("running"):
            raise SystemExit("the board's audio output is not running: nothing to measure")
        self.record = {"output_rate": first.get("output_rate"), "windows": [], "problems": [], "notes": []}
        problems = self.record["problems"]

        cart_first = self.cartridge() if self.cartridge else None
        idle = self.window("idle", lambda: self.sleep(self.idle_s))
        self.log(f"idle {self.idle_s:g} s: {self.describe(idle)}")

        others = self.faults.snapshot_others()
        self.record["others"] = len(others)
        keys = self.faults.test_keys()
        turn = 0
        compacted = 0
        # Bounded: a 256 KiB bank holds 15 saves of 16 KiB, so the store compacts
        # at least once every 16 writes.
        limit = len(keys) + 20 * self.compactions
        while compacted < self.compactions and turn < limit:
            key = keys[turn % len(keys)]
            turn += 1
            holder: dict = {}
            entry = self.window("write", lambda: holder.update(self.write(key)) or holder)
            if "compact_us" in entry:
                entry["kind"] = "compaction"
                compacted += 1
                self.log(f"compaction {compacted}: {entry['compact_us']} us (erase {entry['erase_us']} us); "
                         f"{self.describe(entry)}")
        if compacted < self.compactions:
            problems.append(f"only {compacted} of {self.compactions} compactions in {turn} writes")

        problems += [f"test saves: {p}" for p in self.faults.check_tests()[0]]
        for app, slot in keys:
            self.faults.board.saves.delete(TEST_APPS[app], slot)
        problems += [f"at the end: {p}" for p in self.faults.check_others(others)]

        if cart_first is not None:
            problems += self.check_cartridge(cart_first, self.cartridge())
        self.record["summary"] = self.summary()
        for kind, numbers in self.record["summary"].items():
            if numbers["restarted"]:
                problems.append(f"{kind}: the audio output restarted during a window")
            late = (f"{numbers['starved']} late writes, {numbers['starved_us'] / 1000:.1f} ms in all, "
                    f"by the sound-end counter")
            if numbers["underruns"]:
                problems.append(f"{kind}: {numbers['underruns']} underruns (buffers played again) in "
                                f"{numbers['windows']} windows; {late}")
            elif numbers["starved"]:
                self.record["notes"].append(f"{kind}: no underrun in {numbers['windows']} windows; {late}")
        self.record["passed"] = not problems
        return self.record

    def check_cartridge(self, first: dict, last: dict) -> list[str]:
        """The cartridge ran the whole test: still loaded, not reloaded, and
        its MOD song (when one played) moved on."""
        self.record["cartridge"] = {"first": first, "last": last}
        problems = []
        if not first.get("loaded") or not first.get("name"):
            problems.append("no cartridge was loaded when the test began")
        elif (not last.get("loaded") or last.get("name") != first.get("name")
              or last.get("generation") != first.get("generation")):
            problems.append(f"the cartridge did not run throughout: {first.get('name')} generation "
                            f"{first.get('generation')}, then {last.get('name') or 'none'} generation "
                            f"{last.get('generation')} (loaded {bool(last.get('loaded'))})")
        if int(first.get("mod_position", -1)) >= 0 and first.get("mod_position") == last.get("mod_position"):
            problems.append("the cartridge's MOD song did not move during the test")
        return problems

    @staticmethod
    def describe(entry: dict) -> str:
        return (f"{entry['output_starved']} buffers late, {entry['output_starved_us'] / 1000:.1f} ms dry, "
                f"{entry['underruns']} underruns, longest gap since start {entry['gap_max_us'] / 1000:.1f} ms")

    def summary(self) -> dict:
        result = {}
        for kind in ("idle", "write", "compaction"):
            windows = [w for w in self.record["windows"] if w["kind"] == kind]
            result[kind] = {
                "windows": len(windows),
                "seconds": round(sum(w["host_s"] for w in windows), 3),
                "starved": sum(max(0, w["output_starved"]) for w in windows),
                "starved_us": sum(max(0, w["output_starved_us"]) for w in windows),
                "underruns": sum(max(0, w["underruns"]) for w in windows),
                "restarted": any(w.get("restarted") for w in windows),
            }
            if kind == "compaction" and windows:
                result[kind]["compact_us_max"] = max(int(w["compact_us"]) for w in windows)
                result[kind]["erase_us_max"] = max(int(w["erase_us"]) for w in windows)
        return result


# ---- the real board ----

def _json(saves: HttpSaves, path: str, data: bytes | None = None) -> dict:
    """A JSON reply that, unlike the save routes', has no "ok" member."""
    try:
        reply = json.loads(saves.request(path, data).decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise SystemExit(f"{path}: the device returned invalid JSON") from exc
    if not isinstance(reply, dict):
        raise SystemExit(f"{path}: the device returned {type(reply).__name__}, not an object")
    return reply


def _stress(saves: HttpSaves, body: dict) -> dict:
    reply = _json(saves, "/api/audio/stress", json.dumps(body).encode("utf-8"))
    if reply.get("ok") is False:
        raise SystemExit(f"audio stress test: {reply.get('error', reply)}")
    return reply


def _run_cartridge(saves: HttpSaves, args: argparse.Namespace) -> str:
    """Select a stored slot, as soak does (no slot written), and wait for it
    to start its music. Returns the slot."""
    from prg32.esp32c6.soak_esp32c6 import SETTLE_SECONDS, _Board, _find_slot

    board = _Board(saves.url)
    slot = args.slot or _find_slot(board, args.cartridge)
    try:
        board.select(slot)
    except urllib.error.HTTPError as exc:
        raise SystemExit(f"save-audio: the board refused to run {slot}: HTTP {exc.code} "
                         f"{exc.read().decode('utf-8', 'replace')}") from exc
    time.sleep(SETTLE_SECONDS)
    return slot


def save_audio_cli(args: argparse.Namespace) -> None:
    if args.compactions < 1 or args.idle < 0:
        raise SystemExit("--compactions must be at least 1 and --idle at least 0")
    with_cartridge = bool(args.cartridge or args.slot)
    if with_cartridge and args.stress:
        raise SystemExit("--stress and --cartridge/--slot exclude each other: the stress test refuses "
                         "to run while a cartridge runs")
    saves = HttpSaves(args.url, float(args.timeout))
    saves.require()

    def audio() -> dict:
        return _json(saves, "/api/runtime").get("audio", {})

    def cartridge() -> dict:
        runtime = _json(saves, "/api/runtime")
        return {**runtime.get("cart", {}), "mod_position": runtime.get("audio", {}).get("mod_position", -1)}

    def unused(*_args) -> None:
        raise SystemExit("save-audio does not reset the board")

    slot = _run_cartridge(saves, args) if with_cartridge else None
    faults = SaveFaultTest(Board(saves, unused, unused, unused))
    test = SaveAudioTest(faults, audio, compactions=args.compactions, idle_s=float(args.idle),
                         cartridge=cartridge if with_cartridge else None)
    if slot:
        log_info(f"running the cartridge in {slot} while the store writes")
    stressing = False
    try:
        if args.stress:
            _stress(saves, {"seconds": STRESS_SECONDS})
            stressing = True
            log_info("audio stress test started: every voice busy while the store writes")
        record = test.run()
    finally:
        if stressing:
            _stress(saves, {"stop": True})
            record_stress = _json(saves, "/api/audio/stress")
        saves.close()
    record["stress"] = record_stress if stressing else None
    record["slot"] = slot
    compaction = record["summary"].get("compaction", {})
    log_info(f"compactions: {compaction.get('windows', 0)}, longest {compaction.get('compact_us_max', 0)} us "
             f"(erase {compaction.get('erase_us_max', 0)} us); output dry {compaction.get('starved', 0)} times, "
             f"{compaction.get('starved_us', 0) / 1000:.1f} ms in all")
    if args.out:
        Path(args.out).write_text(json.dumps(record, indent=2) + "\n")
    for note in record["notes"]:
        log_info(note)
    if record["passed"]:
        log_ok(f"save audio: no underrun in {len(record['windows'])} windows "
               f"({compaction.get('windows', 0)} compactions); {record['others']} other saves unchanged")
        return
    for problem in record["problems"]:
        log_error(problem)
    raise SystemExit(1)
