"""Every directed save transfer between running PRG32 targets (Phase F increment 9).

The Phase F exit criterion asks that "all directed cross-platform save
transfers ... pass" (docs/roadmap/unified_platform_plan.md). `save-matrix`
checks it for the targets it is given, each named and reached over the device
protocol (a serial port, or QEMU's socket://) or a board's HTTP API:

    python3 -m prg32 save-matrix --target qemu=socket://127.0.0.1:5555 \\
        --target c6=http://<board> --target p4=/dev/cu.usbmodemXXXX

For target number i it makes one test save on the host, in slot i of the
test application `org.prg32.savematrix`, with its own schema, timestamp and
payload (the first is 16 KiB, the largest save, the second is empty). Then:

1. it imports that save on target i and exports it again ("seed");
2. it imports target i's export on every other target j and exports it from
   j ("copy"), for every directed pair i -> j;
3. it deletes the test saves everywhere.

A step passes when the export equals what was imported except the sequence
number and the CRC, which the receiving console gives it
(docs/software/save_abi.md, "Export and import"). Before importing, every
target must hold no save of the test application; after the run, the other
applications' saves must be listed exactly as before (identity, slot, size,
schema and sequence), so the run touched nothing else.
"""

from __future__ import annotations

import argparse
import json
import struct
import time
from dataclasses import dataclass
from pathlib import Path

from prg32.save.prg32sav import (APP_QUOTA, HEADER_SIZE, MAX_SIZE, SLOT_COUNT, SaveContainer,
                                 SaveFormatError, pack, unpack)
from prg32.save.transfer import HttpSaves, ProtocolSaves
from prg32.utilities.logging import *

TEST_APP = "org.prg32.savematrix"

# Byte offsets of the two header fields a console rewrites on import
# (docs/software/save_abi.md, "Container").
CRC_OFFSET = 16
SEQUENCE_OFFSET = 32

# Payload sizes of the test saves, by target number: the largest save, an
# empty one, then sizes that are not a multiple of the protocol's 960-byte
# export piece.
PAYLOAD_SIZES = (MAX_SIZE, 0, 4999, 961, 2048, 1, 3333, 77, 12)


@dataclass
class Target:
    """One target as named on the command line."""

    name: str
    endpoint: str
    saves: object = None


def parse_target(text: str) -> Target:
    """`NAME=ENDPOINT`: an http(s):// URL, socket://HOST:PORT, or a serial port."""
    name, sep, endpoint = text.partition("=")
    if not sep or not name or not endpoint:
        raise argparse.ArgumentTypeError(f"expected NAME=ENDPOINT, got {text!r}")
    if not all(ch.isalnum() or ch in "-_." for ch in name):
        raise argparse.ArgumentTypeError(f"target name {name!r}: letters, digits, '-', '_' and '.' only")
    return Target(name, endpoint)


def test_payload(index: int, size: int) -> bytes:
    """A payload no other target's test save shares: every byte depends on
    the target number and the byte's position."""
    return bytes((index * 37 + position * 11 + (position >> 8)) & 0xFF for position in range(size))


def test_save(index: int) -> bytes:
    """The host-made container for target number `index`."""
    return pack(SaveContainer(TEST_APP, slot=index, schema=100 + index,
                              payload=test_payload(index, PAYLOAD_SIZES[index]),
                              sequence=0, timestamp=1_765_000_000 + index))


def quota_bytes(count: int) -> int:
    """The stored size of all test saves on one target (each holds them all)."""
    return sum(HEADER_SIZE + PAYLOAD_SIZES[index] for index in range(count))


def compare(imported: bytes, exported: bytes) -> list[str]:
    """What differs between an imported container and its export, apart from
    the sequence and the CRC that the receiving console sets. Empty: equal."""
    try:
        sent = unpack(imported)
        got = unpack(exported)
    except SaveFormatError as exc:
        return [f"not a valid save: {exc}"]
    differences = [f"{field} {getattr(sent, field)!r} -> {getattr(got, field)!r}"
                   for field in ("app_id", "slot", "schema", "timestamp", "flags")
                   if getattr(sent, field) != getattr(got, field)]
    if sent.payload != got.payload:
        differences.append(f"payload differs ({len(sent.payload)} -> {len(got.payload)} bytes)")
    if not differences:
        masked = []
        for blob in (imported, exported):
            raw = bytearray(blob)
            struct.pack_into("<I", raw, CRC_OFFSET, 0)
            struct.pack_into("<I", raw, SEQUENCE_OFFSET, 0)
            masked.append(bytes(raw))
        if masked[0] != masked[1]:
            differences.append("header bytes differ outside the sequence and the CRC")
    return differences


def other_saves(listing: dict) -> list[tuple]:
    """The saves of every application but the test one, as comparable rows."""
    return sorted((save.get("app"), save.get("slot"), save.get("size"), save.get("schema"),
                   save.get("sequence"))
                  for save in listing.get("saves", []) if save.get("app") != TEST_APP)


def connect(target: Target, baud: int, timeout: float):
    if target.endpoint.startswith(("http://", "https://")):
        saves = HttpSaves(target.endpoint, timeout)
    else:
        from prg32.usb_protocol import ProtocolClient, open_stream

        saves = ProtocolSaves(ProtocolClient(open_stream(target.endpoint, baud, timeout), timeout))
    try:
        saves.require()
    except SystemExit:
        saves.close()
        raise
    return saves


def run_matrix(targets: list[Target]) -> dict:
    """Seed, copy and clean up over already connected targets; return the record."""
    record: dict = {"app": TEST_APP, "targets": [t.name for t in targets], "steps": [],
                    "isolation": [], "cleanup": [], "errors": []}
    before = {}
    for target in targets:
        listing = target.saves.list()
        if any(save.get("app") == TEST_APP for save in listing.get("saves", [])):
            raise SystemExit(f"{target.name} already holds saves of {TEST_APP}: delete them first "
                             f"(save-delete --app {TEST_APP})")
        before[target.name] = other_saves(listing)

    exported: dict[str, bytes] = {}
    try:
        for index, target in enumerate(targets):
            export = _step(record, "seed", "host", target, test_save(index), index)
            if not record["steps"][-1]["differences"]:
                # A failed seed leaves nothing to copy from this target.
                exported[target.name] = export
        for index, source in enumerate(targets):
            if source.name not in exported:
                continue
            for dest in targets:
                if dest is not source:
                    _step(record, "copy", source.name, dest, exported[source.name], index)
    finally:
        for target in targets:
            for index in range(len(targets)):
                try:
                    target.saves.delete(TEST_APP, index)
                except SystemExit as exc:
                    record["cleanup"].append(f"{target.name}: slot {index} not deleted: {exc}")
            left = [save for save in target.saves.list().get("saves", []) if save.get("app") == TEST_APP]
            if left:
                record["cleanup"].append(f"{target.name}: {len(left)} test saves left")
            after = other_saves(target.saves.list())
            same = after == before[target.name]
            record["isolation"].append({"target": target.name, "other_saves": len(after), "unchanged": same})
            if not same:
                record["errors"].append(f"{target.name}: other applications' saves changed: "
                                        f"{before[target.name]} -> {after}")
    record["errors"] += record["cleanup"]
    record["errors"] += [f"{step['kind']} {step['source']} -> {step['dest']} slot {step['slot']}: "
                         + "; ".join(step["differences"])
                         for step in record["steps"] if step["differences"]]
    record["passed"] = not record["errors"]
    return record


def _step(record: dict, kind: str, source: str, dest: Target, container: bytes, slot: int) -> bytes:
    started = time.monotonic()
    try:
        stored = dest.saves.import_save(container)
        export = dest.saves.export(TEST_APP, slot)
        differences = compare(container, export)
    except SystemExit as exc:
        stored, export, differences = {}, b"", [str(exc)]
    step = {"kind": kind, "source": source, "dest": dest.name, "slot": slot,
            "bytes": len(container), "sequence": stored.get("sequence"),
            "seconds": round(time.monotonic() - started, 3), "differences": differences}
    record["steps"].append(step)
    status = "equal except sequence and CRC" if not differences else "; ".join(differences)
    line = (f"{kind:4} {source:>8} -> {dest.name:<8} slot {slot} {len(container):>6} bytes, "
            f"sequence {step['sequence']}, {step['seconds']:.2f} s: {status}")
    (log_info if not differences else log_error)(line)
    return export


def save_matrix_cli(args: argparse.Namespace) -> None:
    targets: list[Target] = args.target
    names = [t.name for t in targets]
    if len(targets) < 2:
        raise SystemExit("give at least two --target NAME=ENDPOINT")
    if len(set(names)) != len(names):
        raise SystemExit("target names must differ")
    if len(targets) > SLOT_COUNT:
        # One slot per target; all nine test saves (28,823 bytes) fit one
        # application's quota, so the slot count is the only limit.
        raise SystemExit(f"at most {SLOT_COUNT} targets: each target's test save has its own slot")
    try:
        for target in targets:
            target.saves = connect(target, int(args.baud), float(args.timeout))
        record = run_matrix(targets)
    finally:
        for target in targets:
            if target.saves is not None:
                target.saves.close()
    copies = sum(1 for step in record["steps"] if step["kind"] == "copy" and not step["differences"])
    pairs = len(targets) * (len(targets) - 1)
    if args.out:
        Path(args.out).write_text(json.dumps(record, indent=2) + "\n")
    if not record["passed"]:
        for error in record["errors"]:
            log_error(error)
        raise SystemExit(f"save-matrix: {len(record['errors'])} failures; {copies} of {pairs} directed "
                         "transfers equal")
    log_ok(f"{copies} of {pairs} directed transfers between {', '.join(names)} equal except sequence and "
           f"CRC; test saves deleted, other saves unchanged")


def add_save_matrix_command(subparsers) -> None:
    p = subparsers.add_parser(
        "save-matrix",
        help="copy a test save along every directed pair of running targets and check each copy "
             "(the Phase F transfer criterion)")
    p.add_argument("--target", type=parse_target, action="append", required=True, metavar="NAME=ENDPOINT",
                   help="A running target: NAME=http://<board>, NAME=socket://127.0.0.1:5555, or "
                        "NAME=<serial port>. Give two or more.")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate for serial ports")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol and HTTP response timeout")
    p.add_argument("--out", help="Also write every step and the result as JSON to this file")
    p.set_defaults(func=save_matrix_cli)
