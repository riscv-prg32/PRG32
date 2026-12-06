"""Input trace (Phase E): play a scripted input sequence on a running PRG32 and
compare what the cartridge read, and the game state it computed, with the
expected trace.

The trace cartridge (tests/input_trace/trace.c) records every change of the
button register and axes, and every typed key, as one event, and runs a tiny
game on those events only. This module:

1. builds the cartridge, or takes a built one (``--cartridge``);
2. uploads and runs it over the device protocol (it writes ``--slot``);
3. plays the script's steps: KEY presses, TYPE text, and waits;
4. reads the cartridge's save back, checks its game state against a model of
   the same rules (:func:`replay`), and prints the trace;
5. compares the trace with the expected file, line by line.

Frame numbers and timing are left out of the trace, so the same script gives
the same trace on any target whose input behaves the same. See
docs/software/input_trace.md.
"""

from __future__ import annotations

import argparse
import difflib
import json
import struct
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TRACE_DIR = ROOT / "tests" / "input_trace"
DEFAULT_SOURCE = TRACE_DIR / "trace.c"
DEFAULT_SCRIPT = TRACE_DIR / "default.json"
DEFAULT_EXPECTED = TRACE_DIR / "default.expected.txt"

CARTRIDGE_NAME = "input-trace"
APP_ID = "name:" + CARTRIDGE_NAME
ENTRY_PREFIX = "input_trace"
SAVE_SLOT = 0

# The record (trace.c, trace_record_t), little-endian.
MAGIC = 0x31525449  # 'ITR1'
VERSION = 1
MAX_EVENTS = 128
TEXT_MAX = 63
HEADER = struct.Struct("<IIIIiiIIIII64s")
EVENT = struct.Struct("<BBHhh")
EVENT_INPUT = 1
EVENT_KEY = 2

# The game (trace.c): a 16 x 8 grid, the cursor starting at (8, 4).
GRID_W, GRID_H = 16, 8
START_X, START_Y = 8, 4
FNV_OFFSET = 2166136261
FNV_PRIME = 16777619

BUTTON_NAMES = ("LEFT", "RIGHT", "UP", "DOWN", "A", "B", "START", "C", "D", "L", "R")
KEY_NAMES = {8: "Backspace", 9: "Tab", 10: "Enter", 27: "Escape", 127: "Delete"}
DEFAULT_GAP_MS = 250
STEP_KINDS = ("key", "type", "wait_ms")


class TraceError(ValueError):
    """A script or a save that cannot be used."""


# ---- Script -----------------------------------------------------------------

@dataclass
class Script:
    gap_ms: int
    steps: list[dict] = field(default_factory=list)


def load_script(data: dict, keys: tuple[str, ...] = BUTTON_NAMES) -> Script:
    """Check a script and return it. Each step is one of:

    - ``{"key": ["RIGHT"], "hold_ms": 150}``: press keys together (KEY);
    - ``{"type": "hi\\n"}``: type text for prg32_read_key() (TYPE);
    - ``{"wait_ms": 500}``: wait.

    After a key step the player waits ``hold_ms`` plus the script's
    ``gap_ms``, after a type step ``gap_ms``, so the cartridge sees each step
    on its own."""
    if not isinstance(data, dict) or not isinstance(data.get("steps"), list) or not data["steps"]:
        raise TraceError("a script is a JSON object with a non-empty \"steps\" list")
    gap_ms = data.get("gap_ms", DEFAULT_GAP_MS)
    if not isinstance(gap_ms, int) or not 0 <= gap_ms <= 10000:
        raise TraceError("gap_ms must be 0 to 10000")
    steps = []
    for number, step in enumerate(data["steps"], 1):
        kinds = [kind for kind in STEP_KINDS if isinstance(step, dict) and kind in step]
        if len(kinds) != 1:
            raise TraceError(f"step {number}: give exactly one of key, type, wait_ms")
        kind = kinds[0]
        if kind == "key":
            names = step["key"]
            hold = step.get("hold_ms", 150)
            if not isinstance(names, list) or not names or not all(isinstance(n, str) for n in names):
                raise TraceError(f"step {number}: key is a list of key names")
            unknown = [n for n in names if n.upper() not in keys]
            if unknown:
                raise TraceError(f"step {number}: unknown key {unknown[0]!r} (keys: {', '.join(keys)})")
            if not isinstance(hold, int) or not 1 <= hold <= 10000:
                raise TraceError(f"step {number}: hold_ms must be 1 to 10000")
            steps.append({"key": [n.upper() for n in names], "hold_ms": hold})
        elif kind == "type":
            if not isinstance(step["type"], str) or not step["type"]:
                raise TraceError(f"step {number}: type is a non-empty string")
            steps.append({"type": step["type"]})
        else:
            wait = step["wait_ms"]
            if not isinstance(wait, int) or not 0 <= wait <= 60000:
                raise TraceError(f"step {number}: wait_ms must be 0 to 60000")
            steps.append({"wait_ms": wait})
    return Script(gap_ms=gap_ms, steps=steps)


def read_script(path: Path) -> Script:
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise TraceError(f"cannot read the script {path}: {exc}") from exc
    return load_script(data)


# ---- Record -----------------------------------------------------------------

@dataclass
class Event:
    kind: int
    key: int = 0
    buttons: int = 0
    axis_x: int = 0
    axis_y: int = 0

    def pack(self) -> bytes:
        return EVENT.pack(self.kind, self.key, self.buttons, self.axis_x, self.axis_y)


@dataclass
class GameState:
    cursor_x: int = START_X
    cursor_y: int = START_Y
    score: int = 0
    moves: int = 0
    blocked: int = 0
    submits: int = 0
    text: str = ""
    hash: int = FNV_OFFSET


@dataclass
class Record:
    events_seen: int
    events: list[Event]
    state: GameState


def parse_record(payload: bytes) -> Record:
    """Read the cartridge's save payload (trace_record_t)."""
    size = HEADER.size + MAX_EVENTS * EVENT.size
    if len(payload) < size:
        raise TraceError(f"the save holds {len(payload)} bytes, a trace record {size}")
    (magic, version, seen, hash_value, cursor_x, cursor_y, score, moves, blocked,
     submits, text_length, text) = HEADER.unpack_from(payload, 0)
    if magic != MAGIC:
        raise TraceError(f"the save is not an input trace (magic 0x{magic:08x})")
    if version != VERSION:
        raise TraceError(f"input trace version {version}, this tool reads {VERSION}")
    if text_length > TEXT_MAX:
        raise TraceError(f"text length {text_length} above {TEXT_MAX}")
    events = [Event(*EVENT.unpack_from(payload, HEADER.size + i * EVENT.size))
              for i in range(min(seen, MAX_EVENTS))]
    state = GameState(cursor_x, cursor_y, score, moves, blocked, submits,
                      text[:text_length].decode("ascii", errors="replace"), hash_value)
    return Record(seen, events, state)


# ---- The game, as trace.c plays it ------------------------------------------

def _fnv1a(hash_value: int, data: bytes) -> int:
    for byte in data:
        hash_value = ((hash_value ^ byte) * FNV_PRIME) & 0xFFFFFFFF
    return hash_value


def replay(events: list[Event]) -> GameState:
    """The game state trace.c computes from these events."""
    state = GameState()
    previous = 0

    def step(dx: int, dy: int) -> None:
        x, y = state.cursor_x + dx, state.cursor_y + dy
        if 0 <= x < GRID_W and 0 <= y < GRID_H:
            state.cursor_x, state.cursor_y = x, y
            state.moves += 1
        else:
            state.blocked += 1

    for event in events:
        state.hash = _fnv1a(state.hash, event.pack())
        if event.kind == EVENT_INPUT:
            pressed = event.buttons & ~previous
            previous = event.buttons
            for bit, move in ((0, (-1, 0)), (1, (1, 0)), (2, (0, -1)), (3, (0, 1))):
                if pressed & (1 << bit):
                    step(*move)
            if pressed & (1 << 4):
                state.score += 1
            if pressed & (1 << 5):
                state.score += 2
        elif event.kind == EVENT_KEY:
            if event.key == 8:
                state.text = state.text[:-1]
            elif event.key == 10:
                state.score += len(state.text)
                state.submits += 1
                state.text = ""
            elif 32 <= event.key <= 126 and len(state.text) < TEXT_MAX:
                state.text += chr(event.key)
    return state


# ---- Trace text -------------------------------------------------------------

def button_names(buttons: int) -> str:
    names = [name for bit, name in enumerate(BUTTON_NAMES) if buttons & (1 << bit)]
    return "+".join(names) if names else "none"


def key_name(key: int) -> str:
    if key in KEY_NAMES:
        return KEY_NAMES[key]
    if 32 <= key <= 126:
        return repr(chr(key))
    return f"0x{key:02x}"


def format_trace(record: Record) -> list[str]:
    """The trace as text lines, with no frame numbers or times."""
    lines = [f"events {record.events_seen}"]
    for number, event in enumerate(record.events, 1):
        if event.kind == EVENT_INPUT:
            lines.append(f"{number:3d} input {event.buttons:03x} {button_names(event.buttons)}"
                         f" x={event.axis_x} y={event.axis_y}")
        elif event.kind == EVENT_KEY:
            lines.append(f"{number:3d} key {key_name(event.key)}")
        else:
            lines.append(f"{number:3d} unknown kind {event.kind}")
    if record.events_seen > len(record.events):
        lines.append(f"... {record.events_seen - len(record.events)} more events not kept")
    s = record.state
    lines.append(f"state cursor=({s.cursor_x},{s.cursor_y}) score={s.score} moves={s.moves} "
                 f"blocked={s.blocked} submits={s.submits} text={s.text!r} hash=0x{s.hash:08x}")
    return lines


def check_state(record: Record) -> list[str]:
    """Where the cartridge's game state differs from the model's, or []."""
    if record.events_seen > len(record.events):
        return [f"{record.events_seen} events, only {len(record.events)} kept: cannot replay"]
    model = replay(record.events)
    problems = []
    for name in ("cursor_x", "cursor_y", "score", "moves", "blocked", "submits", "text", "hash"):
        got, want = getattr(record.state, name), getattr(model, name)
        if got != want:
            problems.append(f"{name}: the cartridge has {got!r}, the replayed events give {want!r}")
    return problems


def compare(trace: list[str], expected: list[str]) -> list[str]:
    """A unified diff of the trace against the expected lines, or []."""
    expected = [line for line in expected if line.strip() and not line.startswith("#")]
    if trace == expected:
        return []
    return list(difflib.unified_diff(expected, trace, "expected", "read", lineterm=""))


# ---- Running it -------------------------------------------------------------

def build_trace_cartridge(out: Path, source: Path = DEFAULT_SOURCE) -> Path:
    """Build the trace cartridge (portable, needs the ESP-IDF RISC-V toolchain)."""
    from prg32.cartridge.build_cartridge import build_cartridge_core
    out.parent.mkdir(parents=True, exist_ok=True)
    build_cartridge_core(source=str(source), out=str(out), entry_prefix=ENTRY_PREFIX,
                         tool_prefix="riscv32-esp-elf-", march="rv32imc_zicsr_zifencei",
                         mabi="ilp32", required_features=["read_key"], name=CARTRIDGE_NAME)
    return out


class ProtocolTransport:
    """The trace's device operations over the device protocol (USB, UART, or
    QEMU's socket)."""

    def __init__(self, client) -> None:
        self.client = client

    def prepare(self) -> tuple[str, ...]:
        from prg32.usb_protocol import require_keys, require_type
        keys = require_keys(self.client)
        require_type(self.client)
        return keys

    def delete_save(self) -> None:
        from prg32.usb_protocol import save_delete
        save_delete(self.client, APP_ID, SAVE_SLOT)

    def upload_and_run(self, data: bytes, slot: str) -> None:
        from prg32.usb_protocol import upload_cartridge
        upload_cartridge(self.client, CARTRIDGE_NAME, data, slot, command="run")

    def export_save(self) -> bytes:
        from prg32.usb_protocol import save_export
        return save_export(self.client, APP_ID, SAVE_SLOT)

    def press(self, keys: list[str], hold_ms: int) -> None:
        from prg32.usb_protocol import key_press
        key_press(self.client, keys, hold_ms)

    def type(self, text: str) -> None:
        from prg32.usb_protocol import type_text
        type_text(self.client, text)

    def close(self) -> None:
        self.client.close()


class HttpTransport:
    """The same operations over the board's HTTP API, for a board reached
    only over the network (docs/software/api.md): POST /api/games and
    /api/games/select, POST /api/key, POST /api/type, and the save routes
    GET /api/saves/export and POST /api/saves/delete (Phase E increment 10)."""

    NEEDED = ("/api/key", "/api/type", "/api/saves/export", "/api/saves/delete")

    def __init__(self, url: str, timeout: float = 10.0, app_id: str = APP_ID) -> None:
        self.url = url.rstrip("/")
        self.timeout = timeout
        # app_id: another check cartridge's save (prg32/esp32p4/input_mouse.py).
        self.save_query = urllib.parse.urlencode({"app": app_id, "slot": SAVE_SLOT})

    def request(self, path: str, data: bytes | None = None,
                kind: str = "application/json", timeout: float | None = None) -> bytes:
        request = urllib.request.Request(self.url + path, data=data,
                                         method="POST" if data is not None else "GET",
                                         headers={"Content-Type": kind})
        try:
            with urllib.request.urlopen(request, timeout=timeout or self.timeout) as response:
                return response.read()
        except urllib.error.HTTPError as exc:
            detail = exc.read().decode("utf-8", "replace").strip()
            raise SystemExit(f"{path}: HTTP {exc.code} {detail}") from exc
        except (urllib.error.URLError, OSError) as exc:
            raise SystemExit(f"{path}: {exc}") from exc

    def prepare(self) -> tuple[str, ...]:
        try:
            endpoints = json.loads(self.request("/api"))["endpoints"]
        except (json.JSONDecodeError, KeyError, TypeError) as exc:
            raise SystemExit("the device's /api index is not valid JSON") from exc
        paths = {endpoint.get("path") for endpoint in endpoints}
        missing = [path for path in self.NEEDED if path not in paths]
        if missing:
            raise SystemExit(f"this PRG32 firmware has no {', '.join(missing)} over HTTP "
                             "(firmware before Phase E increment 10)")
        from prg32.usb_protocol import KEYS
        return KEYS

    def delete_save(self) -> None:
        self.request("/api/saves/delete?" + self.save_query, b"")

    def upload_and_run(self, data: bytes, slot: str) -> None:
        query = urllib.parse.urlencode({"slot": slot})
        self.request("/api/games?" + query, data, "application/octet-stream", timeout=60.0)
        self.run_slot(slot)

    def run_slot(self, slot: str) -> None:
        """Start the slot's cartridge again (POST /api/games/select)."""
        query = urllib.parse.urlencode({"slot": slot})
        self.request("/api/games/select?" + query, b"", timeout=30.0)

    def export_save(self) -> bytes:
        return self.request("/api/saves/export?" + self.save_query)

    def press(self, keys: list[str], hold_ms: int) -> None:
        self.request("/api/key", json.dumps({"action": "press", "keys": keys,
                                             "hold_ms": hold_ms}).encode("utf-8"))

    def type(self, text: str) -> None:
        from prg32.esp32c6.type_esp32c6 import http_type_sender
        from prg32.usb_protocol import type_text_with
        type_text_with(http_type_sender(self.url, self.timeout), text)

    def close(self) -> None:
        pass


def _transport(device):
    """A transport, or a ProtocolClient wrapped in one."""
    return device if hasattr(device, "export_save") else ProtocolTransport(device)


def _read_record(device) -> Record:
    from prg32.save.prg32sav import unpack
    return parse_record(unpack(_transport(device).export_save()).payload)


def _wait_started(device, seconds: float) -> Record:
    """The record once the cartridge's init has written it."""
    deadline = time.monotonic() + seconds
    while True:
        try:
            return _read_record(device)
        except (SystemExit, TraceError, ValueError):
            if time.monotonic() >= deadline:
                raise SystemExit(f"the trace cartridge wrote no record within {seconds:g} s")
            time.sleep(0.25)


def play(device, script: Script, log=print) -> None:
    transport = _transport(device)
    for number, step in enumerate(script.steps, 1):
        if "key" in step:
            log(f"step {number}: key {'+'.join(step['key'])} for {step['hold_ms']} ms")
            transport.press(step["key"], step["hold_ms"])
            time.sleep((step["hold_ms"] + script.gap_ms) / 1000.0)
        elif "type" in step:
            log(f"step {number}: type {step['type']!r}")
            transport.type(step["type"])
            time.sleep(script.gap_ms / 1000.0)
        else:
            log(f"step {number}: wait {step['wait_ms']} ms")
            time.sleep(step["wait_ms"] / 1000.0)


# The firmware refuses a cartridge's changed write of a slot within this long
# of the slot's last write (PRG32_SAVE_MIN_INTERVAL_MS, Phase F increment 12);
# the cartridge tries again, so its last events reach the save this late.
SAVE_MIN_INTERVAL_S = 1.0


def _settled_record(device, seconds: float = 8.0) -> Record:
    """Read the record until two reads more than the save interval apart
    agree, so the last events are in."""
    previous = _read_record(device)
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        time.sleep(SAVE_MIN_INTERVAL_S + 0.25)
        current = _read_record(device)
        if current.events_seen == previous.events_seen:
            return current
        previous = current
    return previous


def open_transport(args: argparse.Namespace):
    """HTTP with --url, else the device protocol on --port."""
    if getattr(args, "url", None):
        return HttpTransport(args.url, float(args.timeout))
    from prg32.esp32c6.find_port import resolve_port
    from prg32.usb_protocol import ProtocolClient, open_stream
    if getattr(args, "port_required", False) and not args.port:
        raise SystemExit("give --port (the board's USB-UART bridge) or --url")
    port = resolve_port(args.port)
    return ProtocolTransport(ProtocolClient(open_stream(port, int(args.baud), float(args.timeout)),
                                            float(args.timeout)))


def input_trace_cli(args: argparse.Namespace) -> None:
    from prg32.utilities.logging import log_info, log_ok

    try:
        script = read_script(Path(args.script))
        expected_path = Path(args.expected) if args.expected else None
        if expected_path is None and Path(args.script).resolve() == DEFAULT_SCRIPT.resolve():
            expected_path = DEFAULT_EXPECTED
    except TraceError as exc:
        raise SystemExit(str(exc)) from exc

    if args.cartridge:
        cartridge = Path(args.cartridge)
    else:
        cartridge = build_trace_cartridge(ROOT / "build" / "input-trace" / "input-trace.prg32")
    log_info(f"cartridge: {cartridge}")

    transport = open_transport(args)
    try:
        keys = transport.prepare()
        try:
            script = load_script({"gap_ms": script.gap_ms, "steps": script.steps}, keys)
        except TraceError as exc:
            raise SystemExit(str(exc)) from exc
        transport.delete_save()
        log_info(f"uploading to {args.slot} (it replaces that slot's cartridge) and running it")
        transport.upload_and_run(cartridge.read_bytes(), args.slot)
        start = _wait_started(transport, 15.0)
        if start.events_seen:
            raise SystemExit(f"the cartridge saw {start.events_seen} events before the script began")
        play(transport, script, log=log_info)
        record = _settled_record(transport)
        if not args.keep_save:
            transport.delete_save()
    finally:
        transport.close()

    trace = format_trace(record)
    text = "\n".join(trace) + "\n"
    print(text, end="")
    if args.out:
        Path(args.out).write_text(text, encoding="utf-8")
        log_info(f"trace written to {args.out}")

    failures = check_state(record)
    for problem in failures:
        print(f"game state: {problem}")
    if expected_path is not None:
        try:
            expected = expected_path.read_text(encoding="utf-8").splitlines()
        except OSError as exc:
            raise SystemExit(f"cannot read the expected trace: {exc}") from exc
        diff = compare(trace, expected)
        if diff:
            print("\n".join(diff))
            failures.append(f"the trace differs from {expected_path}")
        else:
            log_ok(f"the trace equals {expected_path}")
    if failures:
        raise SystemExit("input trace FAILED")
    log_ok(f"input trace: {record.events_seen} events, game state as replayed")


def add_input_trace_command(subparsers, target: str, default_port: str | None, port_help: str):
    p = subparsers.add_parser(
        "input-trace",
        help=f"play a scripted input sequence on the {target} and compare what a cartridge read")
    p.add_argument("--script", default=str(DEFAULT_SCRIPT),
                   help="Steps to play: KEY presses, TYPE text, waits (default: tests/input_trace/default.json)")
    p.add_argument("--expected", help="Expected trace (default: tests/input_trace/default.expected.txt "
                                      "with the default script; none otherwise)")
    p.add_argument("--cartridge", help="A built trace cartridge (default: build tests/input_trace/trace.c)")
    p.add_argument("--slot", default="cart7", help="Cartridge slot to write and run it in (default: cart7)")
    p.add_argument("--out", help="Also write the trace to this file")
    p.add_argument("--keep-save", action="store_true", help="Keep the cartridge's save on the device")
    p.add_argument("--port", default=default_port, help=port_help)
    p.add_argument("--url", help="Run it over HTTP instead, e.g. http://<board> "
                                 "(upload, keys, typing and the save over the board's HTTP API)")
    p.add_argument("--baud", default="115200", help="Device protocol baud rate")
    p.add_argument("--timeout", type=float, default=10.0, help="Protocol or HTTP response timeout")
    p.set_defaults(func=input_trace_cli)
    return p
