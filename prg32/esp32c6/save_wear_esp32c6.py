"""Flash wear of the save store on a real board (Phase F increment 10).

``prg32 <esp32c6|esp32p4> save-wear`` measures how much a stream of save
writes wears the board's flash, so that a write limit can be chosen from
numbers (docs/software/save_abi.md, "Flash Wear"). It changes nothing in the
firmware and nothing a cartridge sees.

Wear comes from compactions only: a write programs free bytes, and a
compaction erases every sector of the other 256 KiB bank once
(docs/software/save_abi.md, "On Flash"). The bank `generation` is stored in
the bank header and grows by one at every compaction, so it counts them since
the store was formatted: bank 0 was erased ceil(G / 2) times and bank 1
floor(G / 2) times. A full chip erase starts the count again, so this is the
store's own wear since its format, a lower bound for the chip.

The command:

1. reads the store counters (``store`` of ``save-list``) and reports that
   lifetime count;
2. writes a test save of ``--size`` bytes (application
   ``org.prg32.savewear``, slot 0) ``--writes`` times, as fast as the link
   allows, reading the counters after each write, and counts the writes
   between compactions;
3. compares that count with the model: after a compaction the bank holds its
   32-byte header and the live saves L (the test save's previous version
   included), so floor((B - 32 - L) / s) writes of stored size s fit before
   the next compaction;
4. projects the wear of a cartridge writing that save at each ``--rate``
   (writes per second): erase cycles per sector and hour, and the time to
   ``--endurance`` cycles;
5. deletes the test save and checks that the other saves are unchanged.

With ``--same`` it writes the same payload every time instead (Phase F
increment 11): the store then takes every write after the first without a
flash write, so the run must count no compaction and ``writes - 1`` skipped
writes (the ``skipped`` store counter), and the projection is of the first
write only.

It exits 1 when a measured interval between compactions differs from the
model, when the test save does not read back, or when another save changed.
No cartridge slot is written and no reset is made; a running cartridge keeps
running.
"""

from __future__ import annotations

import argparse
import json
import time
from pathlib import Path

from prg32.esp32c6.save_faults_esp32c6 import stored_size
from prg32.esp32c6.saves_esp32c6 import _connect
from prg32.save.prg32sav import MAX_SIZE, SaveContainer, pack, unpack
from prg32.utilities.logging import *

TEST_APP = "org.prg32.savewear"
TEST_SLOT = 0
BANK_HEADER_SIZE = 32
DEFAULT_SIZE = MAX_SIZE
DEFAULT_WRITES = 150
DEFAULT_RATES = (60.0, 1.0, 1.0 / 60.0)
# The usual program/erase rating of SPI NOR flash; not read from the
# datasheets of these boards' flash chips: pass --endurance for a given chip.
DEFAULT_ENDURANCE = 100_000


def lifetime_erases(generation: int) -> tuple[int, int]:
    """Erases of each bank's sectors since the store's format: bank 0 is
    erased by the format (generation 1) and every odd generation after it,
    bank 1 by every even one."""
    generation = max(int(generation), 0)
    return (generation + 1) // 2, generation // 2


def writes_per_compaction(bank_size: int, live_bytes: int, stored: int) -> int:
    """Writes of stored size `stored` between two compactions, with
    `live_bytes` of live saves (the written save's own previous version
    included) copied by each compaction."""
    room = bank_size - BANK_HEADER_SIZE - live_bytes
    return max(room // stored, 0)


def cycles_per_write(bank_size: int, live_bytes: int, stored: int) -> float:
    """Erase cycles of each sector per write: a compaction erases one bank,
    and the two banks take turns."""
    writes = writes_per_compaction(bank_size, live_bytes, stored)
    return float("inf") if writes == 0 else 1.0 / (2.0 * writes)


def projection(bank_size: int, live_bytes: int, stored: int, rate: float, endurance: int) -> dict:
    """Wear of a stream of `rate` writes per second."""
    per_hour = cycles_per_write(bank_size, live_bytes, stored) * rate * 3600.0
    hours = endurance / per_hour if per_hour > 0 else float("inf")
    return {"writes_per_second": rate, "cycles_per_hour": round(per_hour, 3),
            "hours_to_endurance": round(hours, 1), "days_to_endurance": round(hours / 24.0, 2)}


def describe_hours(hours: float) -> str:
    if hours == float("inf"):
        return "never"
    if hours < 48:
        return f"{hours:,.1f} hours"
    if hours < 24 * 730:
        return f"{hours / 24:,.1f} days"
    return f"{hours / (24 * 365.25):,.1f} years"


def test_payload(size: int, counter: int) -> bytes:
    """A payload that differs at every write when it has room for the
    counter; the schema (the counter too) makes shorter ones differ, since
    the store skips a write equal to the stored save (increment 11)."""
    head = counter.to_bytes(4, "little")
    body = bytes((counter + i * 7) & 0xFF for i in range(max(size - 4, 0)))
    return (head + body)[:size]


def other_saves(listing: dict) -> list[tuple]:
    return sorted((s.get("app"), s.get("slot"), s.get("size"), s.get("schema"), s.get("sequence"))
                  for s in listing.get("saves", []) if s.get("app") != TEST_APP)


def run_wear(saves, size: int, writes: int, rates: list[float], endurance: int,
             same: bool = False) -> dict:
    """Measure over an open save transport; return the record."""
    listing = saves.list()
    store = listing.get("store")
    if not isinstance(store, dict):
        raise SystemExit("this firmware reports no store counters (save-wear needs Phase F increment 3 firmware)")
    if any(s.get("app") == TEST_APP for s in listing.get("saves", [])):
        raise SystemExit(f"the board already holds a save of {TEST_APP}: delete it first")
    others_before = other_saves(listing)
    bank_size = int(store["bank_size"])
    generation_before = int(store["generation"])
    stored = stored_size(size)
    # Live bytes once the test save exists: every other save and one version
    # of the test save, which is what each compaction copies.
    others = int(listing.get("used", 0))
    live = others + stored
    expected = writes_per_compaction(bank_size, live, stored)

    record: dict = {"app": TEST_APP, "same": same, "size": size, "stored": stored, "bank_size": bank_size,
                    "live_bytes": live, "generation_before": generation_before,
                    "lifetime_erases_before": lifetime_erases(generation_before),
                    "expected_writes_per_compaction": expected, "writes": [], "errors": []}
    compactions_seen = 0
    since_compaction = 0
    intervals: list[int] = []
    expected_intervals: list[int] = []
    interval_start = 0
    started = time.monotonic()
    def interval_expected(start: int) -> int:
        # A compaction at the first write copies no test save: it did not
        # exist yet. Every later one copies its previous version.
        return writes_per_compaction(bank_size, others + (stored if start > 1 else 0), stored)

    try:
        last = store
        for counter in range(1, writes + 1):
            data = test_payload(size, 1 if same else counter)
            t0 = time.monotonic()
            saves.import_save(pack(SaveContainer(TEST_APP, TEST_SLOT, 1 if same else counter, data)))
            seconds = time.monotonic() - t0
            now = saves.list().get("store", {})
            compacted = int(now.get("compactions", 0)) - int(last.get("compactions", 0))
            since_compaction += 1
            if compacted:
                if compactions_seen:
                    # The write that compacts starts the next interval.
                    intervals.append(since_compaction - 1)
                    expected_intervals.append(interval_expected(interval_start))
                compactions_seen += compacted
                since_compaction = 1
                interval_start = counter
            record["writes"].append({"n": counter, "seconds": round(seconds, 4), "compacted": compacted,
                                     "generation": now.get("generation"),
                                     "compact_us": now.get("compact_last_us") if compacted else None})
            last = now
        back = unpack(saves.export(TEST_APP, TEST_SLOT))
        if back.payload != test_payload(size, 1 if same else writes):
            record["errors"].append("the test save does not read back as the last write")
    finally:
        saves.delete(TEST_APP, TEST_SLOT)
        final = saves.list()
    elapsed = time.monotonic() - started

    generation_after = int(final.get("store", {}).get("generation", generation_before))
    record.update({
        "seconds": round(elapsed, 2),
        "writes_per_second": round(writes / elapsed, 2) if elapsed > 0 else None,
        "compactions": compactions_seen,
        "intervals": intervals,
        "expected_intervals": expected_intervals,
        "generation_after": generation_after,
        "lifetime_erases_after": lifetime_erases(generation_after),
        "measured_cycles_per_write": round((generation_after - generation_before) / 2.0 / writes, 6),
        "model_cycles_per_write": round(cycles_per_write(bank_size, live, stored), 6),
        "endurance": endurance,
        "projections": [projection(bank_size, live, stored, rate, endurance) for rate in rates],
    })
    skipped = int(final.get("store", {}).get("skipped", -1)) - int(store.get("skipped", 0))
    record["skipped"] = skipped if "skipped" in store else None
    if same:
        if "skipped" not in store:
            record["errors"].append("this firmware has no skipped counter (--same needs Phase F increment 11 "
                                    "firmware)")
        elif skipped != writes - 1:
            record["errors"].append(f"{skipped} writes skipped, expected {writes - 1}")
        # The first write is a real one and may compact; the repeats may not.
        repeat_compactions = sum(w["compacted"] for w in record["writes"][1:])
        if repeat_compactions:
            record["errors"].append(f"{repeat_compactions} compactions while rewriting the same save")
    else:
        wrong = [(n, e) for n, e in zip(intervals, expected_intervals) if n != e]
        if wrong:
            record["errors"].append("writes between compactions differ from the model: "
                                    + ", ".join(f"{n} (model {e})" for n, e in wrong))
        if not intervals:
            record["errors"].append(f"{compactions_seen} compactions in {writes} writes: too few to measure "
                                    f"an interval between two (raise --writes; the model gives {expected} "
                                    "writes between compactions)")
    if other_saves(final) != others_before:
        record["errors"].append("another application's saves changed")
    if any(s.get("app") == TEST_APP for s in final.get("saves", [])):
        record["errors"].append("the test save was not deleted")
    record["passed"] = not record["errors"]
    return record


def print_record(record: dict) -> None:
    b0, b1 = record["lifetime_erases_before"]
    a0, a1 = record["lifetime_erases_after"]
    log_info(f"store wear since its format: generation {record['generation_before']}, bank sectors erased "
             f"{b0} and {b1} times before the run, {a0} and {a1} after")
    log_info(f"{len(record['writes'])} writes of {record['size']} bytes ({record['stored']} stored) in "
             f"{record['seconds']} s ({record['writes_per_second']} per second), {record['compactions']} "
             f"compactions; writes between compactions {sorted(set(record['intervals'])) or 'n/a'}, "
             f"model {record['expected_writes_per_compaction']} (live {record['live_bytes']} bytes)")
    if record.get("same"):
        log_info(f"the same payload every time: {record['skipped']} writes skipped without a flash write")
        return
    log_info(f"erase cycles per sector and write: {record['measured_cycles_per_write']} measured, "
             f"{record['model_cycles_per_write']} model")
    for p in record["projections"]:
        log_info(f"  {p['writes_per_second']:g} writes/s: {p['cycles_per_hour']:,} cycles per sector per hour, "
                 f"{record['endurance']:,} cycles in {describe_hours(p['hours_to_endurance'])}")


def board_state(saves) -> dict:
    """The board's uptime and last reset reason, or {} when it does not say
    (firmware before Phase F increment 14, or no answer)."""
    try:
        runtime = saves.runtime()
    except (SystemExit, OSError, RuntimeError, AttributeError):
        return {}
    if "uptime_ms" not in runtime:
        return {}
    return {"uptime_ms": int(runtime["uptime_ms"]), "reset_reason": runtime.get("reset_reason", "?")}


def restarted_between(before: dict, after: dict, seconds: float) -> bool:
    """True when the board's uptime grew less than the time that passed."""
    if not before or not after:
        return False
    return after["uptime_ms"] < before["uptime_ms"] + seconds * 1000.0 - 5000.0


def wait_for_board(args: argparse.Namespace, seconds: float = 60.0) -> dict:
    """After a failed run: wait for the board to answer again; its state."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            saves = _connect(args)
        except (SystemExit, OSError, RuntimeError):
            time.sleep(2.0)
            continue
        try:
            state = board_state(saves)
        finally:
            saves.close()
        if state:
            return state
        time.sleep(2.0)
    return {}


def describe_board(state: dict) -> str:
    return f"up {state['uptime_ms'] / 1000:.1f} s, last reset {state['reset_reason']}"


def save_wear_cli(args: argparse.Namespace) -> None:
    if not 0 <= args.size <= MAX_SIZE:
        raise SystemExit(f"--size must be 0 to {MAX_SIZE}")
    if args.writes < 1:
        raise SystemExit("--writes must be at least 1")
    rates = args.rate or list(DEFAULT_RATES)
    saves = _connect(args)
    started = time.monotonic()
    before = board_state(saves)
    if before:
        log_info(f"board {describe_board(before)}")
    try:
        record = run_wear(saves, args.size, args.writes, rates, int(args.endurance), args.same)
        after = board_state(saves)
    except SystemExit:
        # The run stopped, often because the board did not answer: say
        # whether it restarted and why (Phase F increment 14). The link is
        # closed first, so that a serial port can be opened again.
        saves.close()
        saves = None
        state = wait_for_board(args)
        if state:
            restarted = restarted_between(before, state, time.monotonic() - started)
            log_error(f"the run stopped; the board answers again, {describe_board(state)}"
                      + (": it restarted during the run" if restarted else ""))
        else:
            log_error("the run stopped and the board did not answer again within 60 s")
        raise
    finally:
        if saves is not None:
            saves.close()
    record["board_before"], record["board_after"] = before, after
    if restarted_between(before, after, time.monotonic() - started):
        record["errors"].append(f"the board restarted during the run ({describe_board(after)})")
        record["passed"] = False
    print_record(record)
    if after:
        log_info(f"board {describe_board(after)}")
    if args.out:
        Path(args.out).write_text(json.dumps(record, indent=2) + "\n")
    if not record["passed"]:
        for error in record["errors"]:
            log_error(error)
        raise SystemExit(1)
    if args.same:
        log_ok("every repeated write was skipped and nothing compacted; test save deleted, other saves unchanged")
    else:
        log_ok("the store compacted where the model says; test save deleted, other saves unchanged")


def add_save_wear_command(subparsers, target: str, port_help: str) -> None:
    p = subparsers.add_parser(
        "save-wear",
        help=f"measure how much a stream of save writes wears the {target}'s flash, and project it")
    link = p.add_mutually_exclusive_group()
    link.add_argument("--port", help=port_help)
    link.add_argument("--url", help="Device HTTP URL (/api/saves and /api/saves/*)")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol and HTTP response timeout")
    p.add_argument("--size", type=int, default=DEFAULT_SIZE,
                   help=f"Payload bytes of the test save (default {DEFAULT_SIZE})")
    p.add_argument("--writes", type=int, default=DEFAULT_WRITES,
                   help=f"Writes of the test save (default {DEFAULT_WRITES}, about ten compactions at 16 KiB)")
    p.add_argument("--rate", type=float, action="append",
                   help="Writes per second to project the wear of; repeatable (default 60, 1 and 1/60)")
    p.add_argument("--endurance", type=int, default=DEFAULT_ENDURANCE,
                   help=f"Erase cycles a sector is rated for (default {DEFAULT_ENDURANCE:,}, the usual SPI NOR "
                        "rating; check the flash chip's datasheet)")
    p.add_argument("--same", action="store_true",
                   help="Write the same payload every time: the store must skip every write after the first "
                        "and never compact (Phase F increment 11 firmware)")
    p.add_argument("--out", help="Also write every write and the result as JSON to this file")
    p.set_defaults(func=save_wear_cli)
