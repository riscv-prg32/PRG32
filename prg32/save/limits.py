"""The save store's limits on a running target (Phase F increment 15).

``prg32 <qemu|esp32c6|esp32p4> save-limits`` checks, on the target's own
store, what the golden save traces check on the host harness: malformed
imports, the quota per application, a full store, and the 64 saves of one
console (docs/software/save_abi.md, "Limits" and "A Full Store"). It uses
host imports and deletes only, so it needs no cartridge, and it writes test
saves of applications named ``org.prg32.savelimits.*`` only:

1. **malformed**: 13 broken containers sent without the host's own check
   (``import_save(check=False)``); each must be refused with its reason and
   leave the store counters as they were (no flash operation);
2. **quota**: one application takes three 16 KiB saves and a fourth that
   reaches its 64 KiB quota to the byte; one byte more is refused, and an
   overwrite within the quota is taken;
3. **full**: 16 KiB saves of new applications fill the bank, then one save
   of exactly the bytes left; a 16 KiB and a 0-byte save are then refused as
   full; a save deleted from the full store frees its room (by a compaction
   that leaves it out, the store counter ``full_deletes``), the room is
   filled again, and the delete repeated;
4. **count**: 0-byte saves until the console holds 64; one more is refused
   as full and a delete frees a place;
5. every test save is deleted, and every other save must be unchanged (its
   application, slot, size, schema and sequence).

Refusals must cost no flash work: the ``appends``, ``compactions`` and
``failures`` counters and the bank's end stay as they were. Steps 3 and 4
need firmware that can delete from a full store (the ``full_deletes``
counter, Phase F increment 15): on older firmware a store filled to within
112 bytes refuses every delete for good, so those steps are skipped there.

It exits 1 when a check fails. It writes no cartridge slot and makes no
reset; a running cartridge keeps running. Filling the store costs a few
compactions (a few erases of each bank sector).
"""

from __future__ import annotations

import argparse
import json
import struct
import time
from pathlib import Path

from prg32.save.prg32sav import (CRC_START, HEADER_SIZE, MAX_SIZE, SaveContainer, pack)
from prg32.utilities.logging import *

TEST_PREFIX = "org.prg32.savelimits."
SLOT_COUNT = 9
MAX_SAVES = 64
# Counters a refusal must leave as they were.
NO_FLASH_WORK = ("appends", "compactions", "failures", "bank_end", "generation")


def stored_size(length: int) -> int:
    """Bytes a save of `length` payload bytes takes in the bank."""
    return (HEADER_SIZE + length + 3) & ~3


def _payload(size: int, seed: int) -> bytes:
    return bytes((seed * 31 + i * 7 + (i >> 8)) & 0xFF for i in range(size))


def container(app: str, slot: int, size: int, seed: int, schema: int = 1) -> bytes:
    return pack(SaveContainer(app, slot, schema, _payload(size, seed)))


def _fix_crc(data: bytearray) -> bytearray:
    import zlib
    struct.pack_into("<I", data, 16, zlib.crc32(bytes(data[CRC_START:])))
    return data


def malformed_cases() -> list[tuple[str, bytes, tuple[str, ...]]]:
    """(name, bytes, reasons): every reason a device may give for it (the
    device protocol and HTTP check a short or long body at different
    places)."""
    app = TEST_PREFIX + "bad"
    good = bytearray(container(app, 0, 32, 1))
    cases: list[tuple[str, bytes, tuple[str, ...]]] = []

    def changed(name: str, offset: int, value: bytes, reasons: tuple[str, ...], crc: bool = True) -> None:
        data = bytearray(good)
        data[offset:offset + len(value)] = value
        cases.append((name, bytes(_fix_crc(data) if crc else data), reasons))

    size_reasons = ("save container size out of range",)
    cases.append(("shorter than a header", bytes(good[:50]),
                  ("first save chunk must hold the 112-byte header",) + size_reasons))
    changed("magic", 0, b"PRG32XXX", ("not a .prg32sav container",))
    changed("version 2", 8, struct.pack("<H", 2), ("unsupported save container version",))
    changed("header size 96", 10, struct.pack("<H", 96), ("unsupported save container version",))
    big = bytearray(container(app, 0, MAX_SIZE, 1)) + b"\x00"
    struct.pack_into("<I", big, 12, MAX_SIZE + 1)
    cases.append(("16 KiB + 1 byte", bytes(_fix_crc(big)), ("save is larger than 16 KiB",) + size_reasons))
    changed("slot 9", 24, struct.pack("<I", 9), ("save slot out of range",))
    changed("flags 1", 20, struct.pack("<I", 1), ("save flags are not zero",))
    changed("reserved byte", 40, b"\x01", ("reserved bytes are not zero",))
    changed("empty identity", 48, b"\x00" * 64, ("invalid application identity",))
    changed("identity with a control byte", 48, (TEST_PREFIX + "\x01").encode(), ("invalid application identity",))
    changed("bytes after the identity's NUL", 48 + len(app) + 2, b"x", ("invalid application identity",))
    cases.append(("one byte more than its length", bytes(good) + b"\x00",
                  ("out-of-order save chunk", "save length does not match the container")))
    changed("CRC", 16, b"\x00\x00\x00\x00", ("save CRC mismatch",), crc=False)
    return cases


def refusal(saves, data: bytes) -> str | None:
    """None when the device stored the container, else its reason."""
    try:
        saves.import_save(data, check=False)
    except SystemExit as exc:
        return str(exc)
    return None


def _store(saves) -> dict:
    listing = saves.list()
    store = listing.get("store")
    if not isinstance(store, dict):
        raise SystemExit("this firmware reports no store counters (save-limits needs Phase F increment 3 firmware)")
    return listing


def _no_flash_work(before: dict, after: dict) -> list[str]:
    return [f"{key} {before.get(key)} -> {after.get(key)}" for key in NO_FLASH_WORK
            if before.get(key) != after.get(key)]


def other_saves(listing: dict) -> list[tuple]:
    return sorted((s.get("app"), s.get("slot"), s.get("size"), s.get("schema"), s.get("sequence"))
                  for s in listing.get("saves", []) if not str(s.get("app", "")).startswith(TEST_PREFIX))


def test_saves(listing: dict) -> list[tuple[str, int]]:
    return [(s["app"], int(s["slot"])) for s in listing.get("saves", [])
            if str(s.get("app", "")).startswith(TEST_PREFIX)]


class Run:
    """The checks of one run and their record."""

    def __init__(self, saves, log=log_info) -> None:
        self.saves = saves
        self.log = log
        self.checks: list[dict] = []

    def check(self, step: str, name: str, ok: bool, detail: str = "") -> bool:
        self.checks.append({"step": step, "name": name, "ok": bool(ok), "detail": detail})
        (self.log if ok else log_error)(f"[{step}] {name}: {'ok' if ok else 'FAILED'}"
                                        + (f" ({detail})" if detail else ""))
        return ok

    def store_and_check(self, step: str, name: str, data: bytes) -> bool:
        why = refusal(self.saves, data)
        return self.check(step, name, why is None, why or "")

    def refused(self, step: str, name: str, data: bytes, reasons: tuple[str, ...]) -> bool:
        before = _store(self.saves)["store"]
        why = refusal(self.saves, data)
        after = _store(self.saves)["store"]
        work = _no_flash_work(before, after)
        ok = why is not None and any(reason in why for reason in reasons) and not work
        detail = (why or "stored") + ("; flash work: " + ", ".join(work) if work else "")
        return self.check(step, name, ok, detail)

    def free(self) -> int:
        listing = self.saves.list()
        return int(listing["capacity"]) - int(listing["used"])

    def delete(self, step: str, name: str, app: str, slot: int) -> bool:
        try:
            deleted = self.saves.delete(app, slot)
        except SystemExit as exc:
            return self.check(step, name, False, str(exc))
        return self.check(step, name, deleted, "" if deleted else "nothing deleted")

    # ---- the steps ----

    def malformed(self) -> None:
        for name, data, reasons in malformed_cases():
            self.refused("malformed", name, data, reasons)

    def quota(self, quota: int) -> None:
        app = TEST_PREFIX + "quota"
        full = stored_size(MAX_SIZE)
        for slot in range(3):
            self.store_and_check("quota", f"16 KiB in slot {slot}", container(app, slot, MAX_SIZE, slot))
        left = quota - 3 * full
        self.refused("quota", "a fourth 16 KiB save", container(app, 3, MAX_SIZE, 3),
                     ("save quota exceeded",))
        exact = left - HEADER_SIZE
        self.refused("quota", f"{exact + 1} bytes, one over the quota", container(app, 3, exact + 1, 4),
                     ("save quota exceeded",))
        self.store_and_check("quota", f"{exact} bytes, the quota to the byte", container(app, 3, exact, 5))
        self.store_and_check("quota", "an overwrite within the quota", container(app, 0, MAX_SIZE, 6))
        used = sum(int(s["size"]) for s in self.saves.list(app).get("saves", []))
        self.check("quota", "the application's saves", used == 3 * MAX_SIZE + exact,
                   f"{used} payload bytes")

    def full(self, has_full_deletes: bool) -> None:
        if not has_full_deletes:
            self.check("full", "skipped: this firmware cannot delete from a full store (needs Phase F "
                       "increment 15)", True)
            return
        filled: list[tuple[str, int]] = []
        n = 0
        while self.free() >= stored_size(MAX_SIZE):
            app, slot = f"{TEST_PREFIX}fill{n // 3}", n % 3
            if not self.store_and_check("full", f"16 KiB fill {app} slot {slot}",
                                        container(app, slot, MAX_SIZE, 20 + n)):
                return
            filled.append((app, slot))
            n += 1
        left = self.free()
        last = TEST_PREFIX + "last"
        if left >= HEADER_SIZE:
            self.store_and_check("full", f"{left - HEADER_SIZE} bytes, the bank to the byte",
                                 container(last, 0, left - HEADER_SIZE, 7))
        self.check("full", "no byte free", self.free() == 0, f"{self.free()} free")
        self.refused("full", "a 16 KiB save", container(last, 1, MAX_SIZE, 8), ("save storage full",))
        self.refused("full", "a 0-byte save", container(last, 1, 0, 9), ("save storage full",))
        if not filled:
            return
        for attempt in (1, 2):
            app, slot = filled[0]
            before = _store(self.saves)["store"]
            if not self.delete("full", f"delete {app} slot {slot} from the full store ({attempt})", app, slot):
                return
            after = _store(self.saves)["store"]
            gained = int(after.get("full_deletes", 0)) - int(before.get("full_deletes", 0))
            self.check("full", "deleted by a compaction that leaves it out", gained == 1,
                       f"full_deletes +{gained}")
            self.check("full", "its room is free", self.free() == stored_size(MAX_SIZE), f"{self.free()} free")
            self.store_and_check("full", "the room taken again", container(app, slot, MAX_SIZE, 40 + attempt))
            self.check("full", "full again", self.free() == 0, f"{self.free()} free")

    def count(self) -> None:
        listing = self.saves.list()
        count = int(listing["count"])
        need = MAX_SAVES - count
        if need * stored_size(0) > self.free():
            self.check("count", f"skipped: {need} more saves do not fit the {self.free()} free bytes", True)
            return
        made: list[tuple[str, int]] = []
        for n in range(need):
            app, slot = f"{TEST_PREFIX}count{n // SLOT_COUNT}", n % SLOT_COUNT
            why = refusal(self.saves, container(app, slot, 0, n))
            if why is not None:
                self.check("count", f"0-byte save {len(made) + count + 1} of {MAX_SAVES}", False, why)
                return
            made.append((app, slot))
        self.check("count", f"{MAX_SAVES} saves on the console", int(self.saves.list()["count"]) == MAX_SAVES)
        extra = f"{TEST_PREFIX}count.extra"
        self.refused("count", "save 65", container(extra, 0, 0, 0), ("save storage full",))
        app, slot = made[-1]
        self.delete("count", "delete one of the 64", app, slot)
        self.store_and_check("count", "its place taken by another application", container(extra, 0, 0, 0))

    def cleanup(self) -> None:
        for app, slot in test_saves(self.saves.list()):
            try:
                self.saves.delete(app, slot)
            except SystemExit as exc:
                self.check("cleanup", f"delete {app} slot {slot}", False, str(exc))


def run_limits(saves, log=log_info) -> dict:
    """Run every step over an open save transport; return the record."""
    listing = _store(saves)
    if test_saves(listing):
        raise SystemExit(f"the target already holds saves of {TEST_PREFIX}*: delete them first "
                         "(save-list shows them)")
    store = listing["store"]
    others_before = other_saves(listing)
    record = {"count_before": listing.get("count"), "used_before": listing.get("used"),
              "capacity": listing.get("capacity"), "app_quota": listing.get("app_quota"),
              "store_before": store, "full_deletes_counter": "full_deletes" in store}
    run = Run(saves, log)
    started = time.monotonic()
    try:
        run.malformed()
        run.quota(int(listing.get("app_quota", 65536)))
        run.full("full_deletes" in store)
        run.cleanup()
        run.count()
    finally:
        run.cleanup()
        final = saves.list()
    record["seconds"] = round(time.monotonic() - started, 1)
    run.check("end", "every test save deleted", not test_saves(final))
    run.check("end", "every other save unchanged", other_saves(final) == others_before)
    record["store_after"] = final.get("store")
    record["checks"] = run.checks
    record["failed"] = [c for c in run.checks if not c["ok"]]
    record["passed"] = not record["failed"]
    return record


def save_limits_cli(args: argparse.Namespace) -> None:
    from prg32.esp32c6.save_wear_esp32c6 import board_state, describe_board, restarted_between
    from prg32.esp32c6.saves_esp32c6 import _connect

    saves = _connect(args)
    started = time.monotonic()
    try:
        before = board_state(saves)
        if before:
            log_info(f"target {describe_board(before)}")
        record = run_limits(saves)
        after = board_state(saves)
    finally:
        saves.close()
    record["board_before"], record["board_after"] = before, after
    if restarted_between(before, after, time.monotonic() - started):
        record["failed"].append({"step": "end", "name": f"the target restarted ({describe_board(after)})"})
        record["passed"] = False
    s0, s1 = record["store_before"], record.get("store_after") or {}
    log_info(f"{len(record['checks'])} checks in {record['seconds']} s; compactions "
             f"{s0.get('compactions')} -> {s1.get('compactions')}, generation {s0.get('generation')} -> "
             f"{s1.get('generation')}, full_deletes {s1.get('full_deletes', 'n/a')}")
    if args.out:
        Path(args.out).write_text(json.dumps(record, indent=2) + "\n")
    if not record["passed"]:
        for check in record["failed"]:
            log_error(f"[{check['step']}] {check['name']}: {check.get('detail', '')}")
        raise SystemExit(1)
    log_ok("the store's limits hold; test saves deleted, other saves unchanged")


def add_save_limits_command(subparsers, target: str, port_help: str, default_port: str | None = None):
    p = subparsers.add_parser(
        "save-limits",
        help=f"check the {target}'s save store limits: malformed imports, the quota, a full store, 64 saves")
    link = p.add_mutually_exclusive_group()
    link.add_argument("--port", default=default_port, help=port_help)
    link.add_argument("--url", help="Device HTTP URL (/api/saves and /api/saves/*)")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol and HTTP response timeout")
    p.add_argument("--out", help="Also write every check and the result as JSON to this file")
    p.set_defaults(func=save_limits_cli)
    return p
