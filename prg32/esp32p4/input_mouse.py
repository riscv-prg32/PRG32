"""prg32_read_mouse() and the mouse's stick axes on the ESP32-P4, checked step
by step with a person at the mouse (Phase E increment 15).

The receiver's mouse was read through prg32_read_mouse() in increment 3; a
wired mouse was not, and no mouse's middle or side buttons, or the axes'
return to 0 when it stops, were checked on the board. This command runs the
mouse check cartridge (tests/input_mouse/mouse.c), which keeps in save slot 0
the movement and wheel counts prg32_read_mouse() returned, its buttons, the
input register, the stick axes, and when the axes last came back to rest. It
asks for one movement, click or wheel turn at a time and reads the save over
HTTP after each:

  move     the counts went the asked way (twice as far as across it), the
           axis went the same way, and once the mouse stopped the axes were
           back at 0 within two 25 ms windows plus two frames (a frame is
           how often the cartridge looks);
  click    the mouse button went down and up alone, and the input register
           showed its PRG32 button (left A, right B, middle SELECT, back L,
           forward R) while it was down;
  wheel    the wheel counts went the asked way.

The back and forward buttons and the wheel can be skipped with a left
click, for a mouse without them. The command fails at the end if any step
did. See docs/hardware/usb_keyboard_mouse.md#checking-the-mouse.
"""

from __future__ import annotations

import argparse
import struct
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

from prg32 import input_trace as it
from prg32.esp32p4.input_latency import fetch

SOURCE = it.ROOT / "tests" / "input_mouse" / "mouse.c"
CARTRIDGE_NAME = "input-mouse"
APP_ID = "name:" + CARTRIDGE_NAME
ENTRY_PREFIX = "input_mouse"

MAGIC = 0x31534D49  # 'IMS1'
VERSION = 1
MAX_EVENTS = 64
HEADER = struct.Struct("<IIIIIIIiiiiiIIII")
EVENT = struct.Struct("<BBbBHhhHI")
EVENT_BUTTONS, EVENT_WHEEL, EVENT_AXES, EVENT_INPUT = 1, 2, 3, 4

MOUSE_LEFT, MOUSE_RIGHT, MOUSE_MIDDLE, MOUSE_BACK, MOUSE_FORWARD = 0x01, 0x02, 0x04, 0x08, 0x10
BTN = {name: 1 << bit for bit, name in enumerate(it.BUTTON_NAMES)}
BTN["SELECT"] = BTN["START"]  # PRG32_BTN_SELECT is START

REST_WINDOW_MS = 50     # two 25 ms windows (docs/hardware/usb_keyboard_mouse.md#mouse)
MOVE_COUNTS = 100       # how far a move step waits for (an 800 dpi mouse: about 3 mm)
DEFAULT_STEP_SECONDS = 120.0
SETTLE_SECONDS = 0.6
POLL_SECONDS = 0.3


@dataclass(frozen=True)
class Event:
    index: int
    kind: int
    mouse_buttons: int
    wheel: int
    input: int
    axis_x: int
    axis_y: int
    ms: int


@dataclass(frozen=True)
class Record:
    events_seen: int
    frames: int
    present: int
    mouse_buttons: int
    input: int
    total_dx: int
    total_dy: int
    total_wheel: int
    axis_x: int
    axis_y: int
    last_move_ms: int
    rest_ms: int
    now_ms: int
    max_frame_ms: int
    events: tuple[Event, ...]  # the ones still in the ring, oldest first


def parse_record(payload: bytes) -> Record:
    need = HEADER.size + MAX_EVENTS * EVENT.size
    if len(payload) != need:
        raise it.TraceError(f"the mouse record is {len(payload)} bytes, expected {need}")
    (magic, version, seen, frames, present, buttons, register, dx, dy, wheel, ax, ay,
     last_move, rest, now, max_frame) = HEADER.unpack_from(payload, 0)
    if magic != MAGIC or version != VERSION:
        raise it.TraceError(f"not a mouse record (magic {magic:#x}, version {version})")
    events = []
    for index in range(max(0, seen - MAX_EVENTS), seen):
        fields = EVENT.unpack_from(payload, HEADER.size + (index % MAX_EVENTS) * EVENT.size)
        kind, mouse_buttons, wheel_counts, _, reg, ex, ey, _, ms = fields
        events.append(Event(index, kind, mouse_buttons, wheel_counts, reg, ex, ey, ms))
    return Record(seen, frames, present, buttons, register, dx, dy, wheel, ax, ay,
                  last_move, rest, now, max_frame, tuple(events))


@dataclass(frozen=True)
class Move:
    prompt: str
    axis: str        # "x" or "y"
    direction: int   # +1 or -1


@dataclass(frozen=True)
class Click:
    prompt: str
    mouse_bit: int
    button: str      # the PRG32 button it presses
    optional: bool = False


@dataclass(frozen=True)
class Wheel:
    prompt: str
    direction: int   # +1 away from you (scrolling up)
    optional: bool = True


SKIP_HINT = "; with no such button, click the left button instead to skip"
STEPS = (
    Move("move the mouse right, in a straight line, a few centimetres, then hold it still", "x", 1),
    Move("move the mouse left, in a straight line, a few centimetres, then hold it still", "x", -1),
    Move("move the mouse toward you, in a straight line, a few centimetres, then hold it still", "y", 1),
    Move("move the mouse away from you, in a straight line, a few centimetres, then hold it still", "y", -1),
    Click("click the left button", MOUSE_LEFT, "A"),
    Click("click the right button", MOUSE_RIGHT, "B"),
    Click("click the middle button (press the wheel)" + SKIP_HINT, MOUSE_MIDDLE, "SELECT",
          optional=True),
    Click("click the back side button" + SKIP_HINT, MOUSE_BACK, "L", optional=True),
    Click("click the forward side button" + SKIP_HINT, MOUSE_FORWARD, "R", optional=True),
    Wheel("turn the wheel away from you (scroll up) a notch or two" + SKIP_HINT, 1),
    Wheel("turn the wheel toward you (scroll down) a notch or two" + SKIP_HINT, -1),
)


@dataclass
class Mouse:
    """What the check needs; functions, so tests can fake them."""
    record: Callable[[], Record]
    say: Callable[[str], None] = print
    step_seconds: float = DEFAULT_STEP_SECONDS
    settle: float = SETTLE_SECONDS
    poll: float = POLL_SECONDS
    sleep: Callable[[float], None] = time.sleep
    clock: Callable[[], float] = time.monotonic
    seen: dict[int, Event] = field(default_factory=dict)  # every event read so far

    def read(self) -> Record:
        """The record now; its events are kept, so a step longer than the
        cartridge's ring still has them all if they were read in time."""
        record = self.record()
        for event in record.events:
            self.seen.setdefault(event.index, event)
        return record

    def since(self, first: int, record: Record) -> list[Event]:
        return [self.seen[i] for i in range(first, record.events_seen) if i in self.seen]

    def missing(self, first: int, record: Record) -> bool:
        """Events after `first` overwritten in the ring before a read."""
        return any(i not in self.seen for i in range(first, record.events_seen))


def _wait(mouse: Mouse, done: Callable[[Record], bool]) -> Record | None:
    deadline = mouse.clock() + mouse.step_seconds
    while True:
        record = mouse.read()
        if done(record):
            return record
        if mouse.clock() >= deadline:
            return None
        mouse.sleep(mouse.poll)


def _result(number: int, prompt: str, result: str, detail: str) -> dict:
    return {"step": number, "prompt": prompt, "result": result, "detail": detail}


def _left_click(events: list[Event]) -> bool:
    """The left button went down and came back up, alone."""
    down = [e for e in events if e.kind == EVENT_BUTTONS and e.mouse_buttons == MOUSE_LEFT]
    return bool(down) and any(e.kind == EVENT_BUTTONS and e.mouse_buttons == 0
                              and e.index > down[0].index for e in events)


def run_move(mouse: Mouse, number: int, step: Move) -> dict:
    start = mouse.read()
    mouse.say(f"step {number}: {step.prompt}")

    def along(record: Record) -> int:
        return (record.total_dx - start.total_dx) if step.axis == "x" else \
               (record.total_dy - start.total_dy)

    def across(record: Record) -> int:
        return (record.total_dy - start.total_dy) if step.axis == "x" else \
               (record.total_dx - start.total_dx)

    def at_rest(record: Record) -> bool:
        return (along(record) * step.direction >= MOVE_COUNTS and record.axis_x == 0
                and record.axis_y == 0 and record.rest_ms >= record.last_move_ms
                and record.last_move_ms > start.last_move_ms)

    end = _wait(mouse, at_rest)
    if end is None:
        record = mouse.read()
        return _result(number, step.prompt, "timed out",
                       f"moved {along(record)} along, {across(record)} across; axes "
                       f"x={record.axis_x} y={record.axis_y}")
    events = mouse.since(start.events_seen, end)
    sign = step.direction
    axis_went = any((e.axis_x if step.axis == "x" else e.axis_y) * sign > 0
                    for e in events if e.kind == EVENT_AXES)
    rest_ms = end.rest_ms - end.last_move_ms
    rest_limit = REST_WINDOW_MS + 2 * end.max_frame_ms
    pressed = {"x": {1: "RIGHT", -1: "LEFT"}, "y": {1: "DOWN", -1: "UP"}}[step.axis][sign]
    direction_pressed = any(e.input & BTN[pressed] for e in events)
    problems = []
    if along(end) * sign < 2 * abs(across(end)):
        problems.append("moved across as much as along")
    if not axis_went:
        problems.append(f"axis {step.axis} never went that way")
    if rest_ms > rest_limit:
        problems.append(f"axes rested {rest_ms} ms after the last movement (limit {rest_limit})")
    if mouse.missing(start.events_seen, end):
        problems.append("events overwritten before they were read")
    detail = (f"{along(end)} counts along, {across(end)} across; axis {step.axis} went that way: "
              f"{'yes' if axis_went else 'no'}; {pressed} pressed: "
              f"{'yes' if direction_pressed else 'no'}; axes at 0 {rest_ms} ms after the last "
              f"movement (limit {rest_limit}, longest frame {end.max_frame_ms} ms)")
    if problems:
        detail += "; " + "; ".join(problems)
    mouse.say(f"step {number}: {detail}")
    return _result(number, step.prompt, "FAIL" if problems else "pass", detail)


def run_click(mouse: Mouse, number: int, step: Click) -> dict:
    start = mouse.read()
    mouse.say(f"step {number}: {step.prompt}")

    def clicked(record: Record) -> bool:
        events = mouse.since(start.events_seen, record)
        downs = [e for e in events if e.kind == EVENT_BUTTONS and e.mouse_buttons & step.mouse_bit]
        if downs and any(e.kind == EVENT_BUTTONS and not e.mouse_buttons & step.mouse_bit
                         and e.index > downs[0].index for e in events):
            return True
        return step.optional and step.mouse_bit != MOUSE_LEFT and _left_click(events)

    end = _wait(mouse, clicked)
    if end is None:
        return _result(number, step.prompt, "timed out", "no click read")
    mouse.sleep(mouse.settle)
    end = mouse.read()
    events = mouse.since(start.events_seen, end)
    downs = [e for e in events if e.kind == EVENT_BUTTONS and e.mouse_buttons & step.mouse_bit]
    if not downs:
        mouse.say(f"step {number}: skipped")
        return _result(number, step.prompt, "skipped", "left click: no such button")
    down = downs[0]
    up = next((e for e in events if e.kind == EVENT_BUTTONS and e.index > down.index
               and not e.mouse_buttons & step.mouse_bit), None)
    if up is None:
        return _result(number, step.prompt, "FAIL", "the button went down and was not read up")
    held = [e for e in events if down.index <= e.index <= up.index]
    others = {e.mouse_buttons & ~step.mouse_bit for e in events if e.kind == EVENT_BUTTONS} - {0}
    shown = any(e.input & BTN[step.button] for e in held)
    problems = []
    if others:
        problems.append("other buttons also went down: " + ", ".join(f"{b:#04x}" for b in sorted(others)))
    if not shown:
        problems.append(f"the input register never showed {step.button}")
    if mouse.missing(start.events_seen, end):
        problems.append("events overwritten before they were read")
    detail = (f"button {step.mouse_bit:#04x} down {up.ms - down.ms} ms; register showed "
              f"{step.button}: {'yes' if shown else 'no'}")
    if problems:
        detail += "; " + "; ".join(problems)
    mouse.say(f"step {number}: {detail}")
    return _result(number, step.prompt, "FAIL" if problems else "pass", detail)


def run_wheel(mouse: Mouse, number: int, step: Wheel) -> dict:
    start = mouse.read()
    mouse.say(f"step {number}: {step.prompt}")

    def turned(record: Record) -> bool:
        return (record.total_wheel != start.total_wheel
                or (step.optional and _left_click(mouse.since(start.events_seen, record))))

    end = _wait(mouse, turned)
    if end is None:
        return _result(number, step.prompt, "timed out", "no wheel counts read")
    mouse.sleep(mouse.settle * 2)
    end = mouse.read()
    counts = end.total_wheel - start.total_wheel
    if counts == 0:
        mouse.say(f"step {number}: skipped")
        return _result(number, step.prompt, "skipped", "left click: no wheel")
    reads = [e.wheel for e in mouse.since(start.events_seen, end) if e.kind == EVENT_WHEEL]
    ok = counts * step.direction > 0 and all(w * step.direction > 0 for w in reads)
    detail = f"{counts} counts in {len(reads)} reads ({' '.join(str(w) for w in reads)})"
    if not ok:
        detail += "; the wrong way"
    mouse.say(f"step {number}: {detail}")
    return _result(number, step.prompt, "pass" if ok else "FAIL", detail)


def run_check(mouse: Mouse, steps=STEPS) -> list[dict]:
    results = []
    for number, step in enumerate(steps, 1):
        if isinstance(step, Move):
            results.append(run_move(mouse, number, step))
        elif isinstance(step, Click):
            results.append(run_click(mouse, number, step))
        else:
            results.append(run_wheel(mouse, number, step))
    return results


def build_mouse_cartridge(out: Path, source: Path = SOURCE) -> Path:
    """Build the mouse check cartridge (needs the ESP-IDF RISC-V toolchain)."""
    from prg32.cartridge.build_cartridge import build_cartridge_core
    out.parent.mkdir(parents=True, exist_ok=True)
    build_cartridge_core(source=str(source), out=str(out), entry_prefix=ENTRY_PREFIX,
                         tool_prefix="riscv32-esp-elf-", march="rv32imc_zicsr_zifencei",
                         mabi="ilp32", required_features=["read_mouse"], name=CARTRIDGE_NAME)
    return out


def input_mouse_cli(args: argparse.Namespace) -> None:
    from prg32.save.prg32sav import unpack
    from prg32.utilities.logging import log_info, log_ok

    url = args.url.rstrip("/")
    status = fetch(url, float(args.timeout))
    if not status.get("usb_hid"):
        raise SystemExit("this firmware has no USB HID host (ESP32-P4 with CONFIG_PRG32_USB_HID only)")
    if not any(item.get("mouse") for item in status.get("interfaces", [])):
        raise SystemExit("no USB mouse is open on the board (plug one into port 1; "
                         "firmware before Phase E increment 11 does not say)")
    transport = it.HttpTransport(url, float(args.timeout), app_id=APP_ID)
    transport.prepare()
    cartridge = args.cartridge or build_mouse_cartridge(
        it.ROOT / "build" / "input-mouse" / "input-mouse.prg32")
    log_info(f"uploading the mouse check cartridge to {args.slot} (it replaces that slot's cartridge)")
    transport.delete_save()
    transport.upload_and_run(open(cartridge, "rb").read(), args.slot)

    def record() -> Record:
        return parse_record(unpack(transport.export_save()).payload)

    deadline = time.monotonic() + 15.0
    while True:
        try:
            first = record()
            break
        except (SystemExit, it.TraceError, ValueError):
            if time.monotonic() >= deadline:
                raise SystemExit("the mouse check cartridge wrote no record within 15 s")
            time.sleep(0.25)
    if not first.present:
        raise SystemExit("the cartridge reads no mouse: prg32_read_mouse() returned 0")

    mouse = Mouse(record=record, say=log_info, step_seconds=float(args.step_seconds))
    try:
        results = run_check(mouse)
    finally:
        if not args.keep_save:
            try:
                transport.delete_save()
            except SystemExit:
                pass
    for result in results:
        print(f"{result['result']:9} step {result['step']}: {result['prompt']}: {result['detail']}")
    bad = [r for r in results if r["result"] not in ("pass", "skipped")]
    if bad:
        raise SystemExit(f"mouse check FAILED: {len(bad)} of {len(results)} steps")
    log_ok(f"mouse check: {len(results)} steps, "
           f"{sum(r['result'] == 'skipped' for r in results)} skipped")


def add_input_mouse_command(subparsers) -> argparse.ArgumentParser:
    p = subparsers.add_parser(
        "input-mouse",
        help="check prg32_read_mouse() and the mouse's axes and buttons, step by step, "
             "while you use a USB mouse")
    p.add_argument("--url", required=True, help="Device HTTP URL")
    p.add_argument("--slot", default="cart7",
                   help="Slot for the mouse check cartridge (overwritten; default cart7)")
    p.add_argument("--step-seconds", type=float, default=DEFAULT_STEP_SECONDS,
                   help=f"How long to wait for each step (default {DEFAULT_STEP_SECONDS:g})")
    p.add_argument("--cartridge", help="A mouse check cartridge already built")
    p.add_argument("--keep-save", action="store_true", help="Keep the cartridge's save")
    p.add_argument("--timeout", type=float, default=10.0, help="HTTP response timeout")
    p.set_defaults(func=input_mouse_cli)
    return p
