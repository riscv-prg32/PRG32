"""Save store faults on a real board: compaction timing and resets (Phase F increment 3).

``prg32 <esp32c6|esp32p4> save-faults`` checks the save store's commit rule
(docs/software/save_abi.md, "On Flash") on the board's own flash, the part the
golden save trace can only model:

1. it keeps a copy of every save already on the board (other applications'
   saves are compared byte for byte at the end, and may be written to
   ``--backup-dir``);
2. it imports test saves for two test applications (``org.prg32.savefaults.a``
   and ``.b``, slots 0 to 2, 16 KiB each) and rewrites them until the store
   compacts ``--compactions`` times, reading the store counters after every
   write: how long a commit, an erase, and a compaction take on that flash;
3. ``--resets`` times, it brings the store to the write that compacts, sends
   that write, and resets the chip ``delay`` seconds after the last byte has
   left the host, the delays spread from 0 to ``--window-scale`` (1.5) times
   the time that write needs: over the device protocol, the compaction and
   commit the counters measured in step 2 (the board has the last chunk
   almost at once); over HTTP, the round trip of a compacting write, since
   the body can still be on its way when the host has sent it. After the
   reboot it checks that every test slot reads its old or its new save (the
   reset one) or its own save (the others), that every other application's
   save is unchanged, and that the store accepts the next write. The resets
   must land on both sides of the commit, some leaving the old save and some
   the new one, or the run fails: the window then missed part of the write;
4. it deletes the test saves.

A reset is not a power cut. The reset line (RTS of the board's USB-UART
bridge, through the usual auto-reset circuit) stops the chip; the flash chip
keeps its supply and finishes the erase or program it was given. What the
test shows is that a stop at any point of the store's sequence of flash
operations, on real flash, leaves every save old or new. Cutting the
supply needs a switched supply and is not done here.

Transports: the device protocol (``--port``; the ESP32-P4's UART bridge is
both the protocol and the reset port) or HTTP (``--url``; then
``--reset-port`` names the bridge whose RTS resets the chip, the ESP32-C6
``pcb1`` board's ``usbserial`` port).

Each compaction erases one 256 KiB bank: a default run erases about a dozen.
"""

from __future__ import annotations

import argparse
import json
import struct
import threading
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

from prg32.save.prg32sav import HEADER_SIZE, MAX_SIZE, SaveContainer, SaveFormatError, pack, unpack
from prg32.save.transfer import HttpSaves, ProtocolSaves
from prg32.utilities.logging import *

TEST_APPS = ("org.prg32.savefaults.a", "org.prg32.savefaults.b")
TEST_SLOTS = (0, 1, 2)
TEST_SCHEMA = 3
PAYLOAD_MAGIC = b"PFLT"
PAYLOAD_PREFIX = struct.Struct("<4sIII")   # magic, app index, slot, write counter

DEFAULT_COMPACTIONS = 3
DEFAULT_RESETS = 8
DEFAULT_WINDOW_SCALE = 1.5
BOOT_TIMEOUT = 60.0
RESET_PULSE = 0.1


def stored_size(length: int) -> int:
    """Bytes a container takes in a bank (save_abi.md, "On Flash")."""
    return (HEADER_SIZE + length + 3) & ~3


def payload(app_index: int, slot: int, counter: int, size: int = MAX_SIZE) -> bytes:
    """A test save: its own name and counter first, then bytes from them."""
    head = PAYLOAD_PREFIX.pack(PAYLOAD_MAGIC, app_index, slot, counter)
    seed = (counter * 2654435761 + app_index * 97 + slot * 13) & 0xFFFFFFFF
    body = bytearray(size - len(head))
    for i in range(len(body)):
        seed = (seed * 1103515245 + 12345) & 0xFFFFFFFF
        body[i] = seed >> 24
    return head + bytes(body)


def container(app_index: int, slot: int, counter: int, size: int = MAX_SIZE) -> bytes:
    return pack(SaveContainer(TEST_APPS[app_index], slot, TEST_SCHEMA,
                              payload(app_index, slot, counter, size)))


def decode_counter(data: bytes, app_index: int, slot: int, size: int = MAX_SIZE) -> int | None:
    """The counter of an exported test save, or None when its bytes are not
    exactly a test save of that application and slot (a mixed or damaged save)."""
    try:
        save = unpack(data)
    except SaveFormatError:
        return None
    if save.app_id != TEST_APPS[app_index] or save.slot != slot or len(save.payload) < PAYLOAD_PREFIX.size:
        return None
    magic, app, slot_in, counter = PAYLOAD_PREFIX.unpack_from(save.payload)
    if magic != PAYLOAD_MAGIC or app != app_index or slot_in != slot:
        return None
    return counter if save.payload == payload(app_index, slot, counter, size) else None


def pulse_reset(stream) -> None:
    """Reset the chip through a USB-UART bridge's auto-reset circuit: EN is
    low while RTS is asserted and DTR is not. DTR stays released, so the chip
    boots the application (DTR asserted while RTS is released would select
    download mode instead)."""
    stream.dtr = False
    stream.rts = True
    time.sleep(RESET_PULSE)
    stream.rts = False


def percentile(values: list[float], fraction: float) -> float:
    ordered = sorted(values)
    if not ordered:
        return 0.0
    return ordered[min(len(ordered) - 1, int(fraction * len(ordered)))]


@dataclass
class Board:
    """What the test needs from the board; ``SaveFaultTest`` takes one, so
    tests can replace the board with a model."""

    saves: object                                   # ProtocolSaves or HttpSaves
    reset: Callable[[], None]                       # pulse the reset line
    send_and_reset: Callable[[bytes, float], None]  # send an import, reset after a delay
    wait_boot: Callable[[], None]                   # until the device answers again
    # Where the reset delay starts: "device" when the board has the write
    # at once (the window is the store's own time), "host" when it may still
    # be in transit (the window is the host's round trip).
    window_from: str = "host"


@dataclass
class SaveFaultTest:
    board: Board
    compactions: int = DEFAULT_COMPACTIONS
    resets: int = DEFAULT_RESETS
    window_scale: float = DEFAULT_WINDOW_SCALE
    size: int = MAX_SIZE
    log: Callable[[str], None] = print
    counters: dict = field(default_factory=dict)    # (app index, slot) -> counter
    record: dict = field(default_factory=dict)

    # ---- the store ----

    def store(self) -> dict:
        store = self.board.saves.list().get("store")
        if not isinstance(store, dict):
            raise SystemExit("this firmware reports no save store counters "
                             "(save-faults needs Phase F increment 3 firmware)")
        return store

    def next_write_compacts(self, store: dict) -> bool:
        return bool(store.get("dirty")) or \
            int(store["bank_end"]) + stored_size(self.size) > int(store["bank_size"])

    def test_keys(self) -> list[tuple[int, int]]:
        return [(app, slot) for app in range(len(TEST_APPS)) for slot in TEST_SLOTS]

    def write(self, key: tuple[int, int]) -> tuple[float, dict, dict]:
        """Rewrite one test save; return the host round trip and the store
        counters before and after."""
        before = self.store()
        counter = self.counters.get(key, -1) + 1
        start = time.monotonic()
        self.board.saves.import_save(container(key[0], key[1], counter, self.size))
        elapsed = time.monotonic() - start
        self.counters[key] = counter
        return elapsed, before, self.store()

    # ---- other applications' saves ----

    def snapshot_others(self) -> dict[tuple[str, int], bytes]:
        others = {}
        for save in self.board.saves.list().get("saves", []):
            if save.get("app") in TEST_APPS:
                continue
            key = (save["app"], int(save["slot"]))
            others[key] = self.board.saves.export(*key)
        return others

    def check_others(self, others: dict[tuple[str, int], bytes]) -> list[str]:
        problems = []
        listed = {(s.get("app"), int(s.get("slot", -1))) for s in self.board.saves.list().get("saves", [])
                  if s.get("app") not in TEST_APPS}
        if listed != set(others):
            problems.append(f"other applications' saves changed: {sorted(set(others) ^ listed)}")
        for key, data in others.items():
            if key in listed and self.board.saves.export(*key) != data:
                problems.append(f"{key[0]} slot {key[1]} differs from its copy")
        return problems

    def check_tests(self, reset_key: tuple[int, int] | None = None, new: int | None = None) -> tuple[list[str], str]:
        """Every test slot reads its own save; the reset one its old or new.
        Returns the problems and what the reset slot held ("old" or "new")."""
        problems = []
        outcome = ""
        for key in self.test_keys():
            app, slot = key
            data = self.board.saves.export(TEST_APPS[app], slot)
            counter = decode_counter(data, app, slot, self.size)
            if key == reset_key:
                if counter == self.counters[key]:
                    outcome = "old"
                elif counter == new:
                    outcome = "new"
                    self.counters[key] = new
                else:
                    problems.append(f"{TEST_APPS[app]} slot {slot}: neither old ({self.counters[key]}) "
                                    f"nor new ({new}): {counter}")
            elif counter != self.counters.get(key):
                problems.append(f"{TEST_APPS[app]} slot {slot}: expected {self.counters.get(key)}, read {counter}")
        return problems, outcome

    # ---- the run ----

    def run(self) -> dict:
        board = self.board
        start_store = self.store()
        self.log(f"store at the start: bank {start_store['bank']} generation {start_store['generation']}, "
                 f"{start_store['bank_end']} of {start_store['bank_size']} bytes written")
        others = self.snapshot_others()
        self.record = {"others": len(others), "start": start_store, "writes": [],
                       "compactions": [], "resets": [], "problems": []}
        problems = self.record["problems"]

        self.log(f"writing the test saves: {len(self.test_keys())} slots of {self.size} bytes")
        for key in self.test_keys():
            self.write(key)

        # Step 2: compactions without a reset, timed.
        keys = self.test_keys()
        turn = 0
        compact_times: list[float] = []
        while len(self.record["compactions"]) < self.compactions:
            key = keys[turn % len(keys)]
            turn += 1
            elapsed, before, after = self.write(key)
            if int(after["compactions"]) > int(before["compactions"]):
                compact_times.append(elapsed)
                entry = {"host_s": round(elapsed, 4), "compact_us": after["compact_last_us"],
                         "erase_us": after["erase_last_us"], "copied": after["copied_last"],
                         "append_us": after["append_last_us"]}
                self.record["compactions"].append(entry)
                self.log(f"compaction {len(self.record['compactions'])}: {entry['compact_us']} us "
                         f"(erase {entry['erase_us']} us, {entry['copied']} bytes copied), "
                         f"write {elapsed:.3f} s at the host")
            else:
                self.record["writes"].append({"host_s": round(elapsed, 4), "append_us": after["append_last_us"]})
        write_us = [w["append_us"] for w in self.record["writes"]]
        self.record["timing"] = {
            "append_us_median": percentile(write_us, 0.5),
            "append_us_max": max(write_us, default=0),
            "write_host_s_median": round(percentile([w["host_s"] for w in self.record["writes"]], 0.5), 4),
            "compact_us_max": max((c["compact_us"] for c in self.record["compactions"]), default=0),
            "erase_us_max": max((c["erase_us"] for c in self.record["compactions"]), default=0),
            "compact_host_s_median": round(percentile(compact_times, 0.5), 4),
        }
        problems += [f"after the timed compactions: {p}" for p in self.check_tests()[0]]

        # Step 3: resets during the write that compacts.
        if board.window_from == "device":
            work = [(int(c["compact_us"]) + int(c["append_us"])) / 1e6 for c in self.record["compactions"]]
            window = max(work, default=0.0)
        else:
            window = percentile(compact_times, 0.5)
        window = (window or 1.0) * self.window_scale
        self.record["window_s"] = round(window, 4)
        self.record["window_from"] = board.window_from
        self.log(f"resets at 0 to {window:.3f} s after the last byte is sent ({board.window_from} time "
                 f"x {self.window_scale:g})")
        for i in range(self.resets):
            delay = window * i / max(1, self.resets - 1)
            store = self.store()
            while not self.next_write_compacts(store):
                key = keys[turn % len(keys)]
                turn += 1
                self.write(key)
                store = self.store()
            key = keys[turn % len(keys)]
            turn += 1
            new = self.counters[key] + 1
            board.send_and_reset(container(key[0], key[1], new, self.size), delay)
            board.wait_boot()
            after = self.store()
            found, outcome = self.check_tests(key, new)
            found += self.check_others(others)
            compacted_now = int(after["generation"]) > int(store["generation"])
            phase = "committed" if outcome == "new" else ("compacted" if compacted_now else "before")
            entry = {"delay_s": round(delay, 4), "slot": f"{TEST_APPS[key[0]]}:{key[1]}",
                     "outcome": outcome, "phase": phase, "generation_before": store["generation"],
                     "generation_after": after["generation"], "dirty_after": bool(after.get("dirty")),
                     "mounts": after.get("mounts"), "problems": found}
            # The store must take the next write (it compacts first when dirty).
            try:
                self.write(key)
                entry["next_write"] = "ok"
            except SystemExit as exc:
                entry["next_write"] = str(exc)
                found.append(f"the write after the reset failed: {exc}")
            self.record["resets"].append(entry)
            problems += [f"reset {i + 1}: {p}" for p in found]
            compacted = "compaction finished" if int(after["generation"]) > int(store["generation"]) \
                else "compaction not finished"
            self.log(f"reset {i + 1}/{self.resets} at {delay:.3f} s: slot {outcome or '?'}, {compacted}"
                     f"{', bank dirty' if entry['dirty_after'] else ''}; "
                     f"{'OK' if not found else '; '.join(found)}")

        # The resets must reach both sides of the commit.
        phases = [entry["phase"] for entry in self.record["resets"]]
        self.record["phases"] = {name: phases.count(name) for name in ("before", "compacted", "committed")}
        if self.resets >= 3 and not (self.record["phases"]["committed"] and
                                     self.record["phases"]["before"] + self.record["phases"]["compacted"]):
            problems.append(f"the resets did not land on both sides of the commit ({self.record['phases']}): "
                            "change --window-scale")

        # Step 4: remove the test saves and check the others once more.
        for app, slot in self.test_keys():
            board.saves.delete(TEST_APPS[app], slot)
        problems += [f"at the end: {p}" for p in self.check_others(others)]
        self.record["end"] = self.store()
        self.record["passed"] = not problems
        return self.record


# ---- the real board ----

def _protocol_board(args: argparse.Namespace) -> Board:
    from prg32.esp32c6.find_port import resolve_port
    from prg32.usb_protocol import (MAX_CHUNK, SAVE_IMPORT, Frame, ProtocolClient, encode_frame,
                                    hello, open_stream)

    port = resolve_port(args.port)
    client = ProtocolClient(open_stream(port, int(args.baud), float(args.timeout)), float(args.timeout))
    saves = ProtocolSaves(client)
    saves.require()
    reset_stream = client.stream
    if args.reset_port and args.reset_port != port:
        reset_stream = _open_reset_port(args.reset_port)

    def reset() -> None:
        pulse_reset(reset_stream)

    def send_and_reset(data: bytes, delay: float) -> None:
        # Every chunk but the last is acknowledged as save-import sends it;
        # the device stores the save when the last one arrives.
        chunks = [data[offset:offset + MAX_CHUNK] for offset in range(0, len(data), MAX_CHUNK)]
        for index, chunk in enumerate(chunks[:-1]):
            payload = struct.pack("<I", index * MAX_CHUNK) + chunk
            client.require_status(client.request(SAVE_IMPORT, payload, timeout=30.0))
        client.request_id += 1
        last = struct.pack("<I", (len(chunks) - 1) * MAX_CHUNK) + chunks[-1]
        client.stream.write(encode_frame(Frame(SAVE_IMPORT, client.request_id, last, 0)))
        client.stream.flush()
        time.sleep(delay)
        reset()

    def wait_boot() -> None:
        deadline = time.monotonic() + BOOT_TIMEOUT
        time.sleep(1.0)
        client.decoder = type(client.decoder)()
        while time.monotonic() < deadline:
            try:
                client.stream.reset_input_buffer()
                hello(client)
                return
            except SystemExit:
                time.sleep(0.5)
        raise SystemExit(f"the board did not answer HELLO within {BOOT_TIMEOUT:.0f} s of the reset")

    return Board(saves, reset, send_and_reset, wait_boot, window_from="device")


def _open_reset_port(port: str):
    """Open the bridge whose RTS resets the chip. Opening it may reset the
    chip once (macOS asserts both lines at open, and pyserial then releases
    DTR first); the test waits for the board after opening."""
    import serial

    stream = serial.Serial()
    stream.port = port
    stream.baudrate = 115200
    stream.timeout = 0.2
    stream.dtr = False
    stream.rts = False
    stream.open()
    return stream


def _http_board(args: argparse.Namespace) -> Board:
    import http.client
    import urllib.parse

    if not args.reset_port:
        raise SystemExit("--reset-port is required with --url: the USB-UART bridge whose RTS resets the board")
    saves = HttpSaves(args.url, float(args.timeout))
    reset_stream = _open_reset_port(args.reset_port)

    def reset() -> None:
        pulse_reset(reset_stream)

    def send_and_reset(data: bytes, delay: float) -> None:
        url = urllib.parse.urlsplit(saves.url)
        connection = http.client.HTTPConnection(url.hostname, url.port or 80, timeout=float(args.timeout))
        try:
            # request() returns once the whole body is written to the socket.
            connection.request("POST", "/api/saves/import", body=data,
                               headers={"Content-Type": "application/octet-stream"})
            time.sleep(delay)
            reset()
        finally:
            connection.close()

    def wait_boot() -> None:
        deadline = time.monotonic() + BOOT_TIMEOUT
        time.sleep(2.0)
        while time.monotonic() < deadline:
            try:
                saves.request("/api/runtime", timeout=3.0)
                return
            except SystemExit:
                time.sleep(1.0)
        raise SystemExit(f"the board's HTTP API did not answer within {BOOT_TIMEOUT:.0f} s of the reset")

    return Board(saves, reset, send_and_reset, wait_boot)


def save_faults_cli(args: argparse.Namespace) -> None:
    if args.compactions < 1 or args.resets < 0 or args.window_scale <= 0:
        raise SystemExit("--compactions must be at least 1, --resets at least 0, --window-scale above 0")
    if not args.url and getattr(args, "port_required", False) and not args.port:
        raise SystemExit("--port is required (or --url with --reset-port)")
    board = _http_board(args) if args.url else _protocol_board(args)
    if args.url:
        # Opening the reset port may have reset the board.
        board.wait_boot()
        board.saves.require()
    test = SaveFaultTest(board, compactions=args.compactions, resets=args.resets,
                         window_scale=float(args.window_scale))
    if args.backup_dir:
        out_dir = Path(args.backup_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        from prg32.esp32c6.saves_esp32c6 import save_file_name

        for (app, slot), data in test.snapshot_others().items():
            (out_dir / save_file_name(app, slot)).write_bytes(data)
        log_info(f"copied the board's saves to {out_dir}")
    try:
        record = test.run()
    finally:
        board.saves.close()
    timing = record.get("timing", {})
    log_info(f"commit of a {MAX_SIZE}-byte save: median {timing.get('append_us_median')} us, "
             f"max {timing.get('append_us_max')} us; compaction max {timing.get('compact_us_max')} us "
             f"(erase {timing.get('erase_us_max')} us)")
    if args.out:
        Path(args.out).write_text(json.dumps(record, indent=2) + "\n")
    if record["passed"]:
        phases = record.get("phases", {})
        log_ok(f"save faults: {len(record['resets'])} resets around compacting writes "
               f"({phases.get('before', 0)} before the compaction finished, {phases.get('compacted', 0)} "
               f"after it and before the commit, {phases.get('committed', 0)} after the commit), "
               f"every save old or new, {record['others']} other saves unchanged")
        return
    for problem in record["problems"]:
        log_error(problem)
    raise SystemExit(1)
