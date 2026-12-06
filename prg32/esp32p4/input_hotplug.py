"""USB hotplug on the ESP32-P4: unplug a device while a button is held, plug
it back in, and check what a cartridge reads (Phase E increment 11).

The plan asks for hotplug and state release: a device unplugged in the middle
of a press must release its buttons and axes at once, and the same device
plugged back in must work again, as often as it is done. This command checks
that with a person at the board, who handles the cable while it prompts:

  1. it runs the input trace cartridge (tests/input_trace/trace.c) over HTTP,
     which records every change of the input register and the axes;
  2. "hold a button": it waits for the cartridge to record a press that
     stays for a second (a mouse nudge returns to rest by itself);
  3. "keep holding and unplug": it waits for the firmware to count a
     disconnection (GET /api/input/latency, "disconnects"), then checks that
     the cartridge recorded the release (register 0, axes 0) and nothing
     else since the press;
  4. "plug it back in": it waits until the same HID interfaces are open
     again (the "interfaces" list: their parts, not their USB addresses,
     which change);
  5. "press and release a button": it waits for both to be recorded.

It repeats this --cycles times and then checks that the firmware counted no
failed open or start. A release seen before the disconnection means the
button was let go too early: that cycle is repeated, not failed.

The cartridge is restarted at every cycle, and while it waits for the press,
because it keeps only its first 128 events. Do not move a mouse during the
check: each movement is an event.
See docs/hardware/usb_keyboard_mouse.md#hotplug.
"""

from __future__ import annotations

import argparse
import time
from collections import Counter
from dataclasses import dataclass, field
from typing import Callable

from prg32 import input_trace as it
from prg32.esp32p4.input_latency import fetch

DEFAULT_CYCLES = 3
DEFAULT_STEP_SECONDS = 120.0
POLL_SECONDS = 0.3
STEADY_SECONDS = 1.0


class HotplugError(Exception):
    """A check failed; the message says which."""


class RecordFull(HotplugError):
    """The cartridge kept no room for more events."""


class TooEarly(Exception):
    """The button was released before the device was unplugged."""


def interface_kinds(status: dict) -> Counter:
    """The open HID interfaces by their parts, ignoring USB addresses."""
    kinds = Counter()
    for item in status.get("interfaces", []):
        parts = [name for name in ("controller", "keyboard", "mouse") if item.get(name)]
        kinds["+".join(parts) or "none"] += 1
    return kinds


def describe(kinds: Counter) -> str:
    return ", ".join(f"{count} {kind}" for kind, count in sorted(kinds.items())) or "none"


def is_input(event: it.Event) -> bool:
    return event.kind == it.EVENT_INPUT


def is_held(event: it.Event) -> bool:
    return is_input(event) and (event.buttons != 0 or event.axis_x != 0 or event.axis_y != 0)


def is_released(event: it.Event) -> bool:
    return is_input(event) and event.buttons == 0 and event.axis_x == 0 and event.axis_y == 0


def event_text(event: it.Event) -> str:
    return (f"{event.buttons:03x} {it.button_names(event.buttons)} "
            f"x={event.axis_x} y={event.axis_y}")


@dataclass
class Board:
    """What the check needs from the board; functions, so tests can fake it."""
    status: Callable[[], dict]           # GET /api/input/latency
    record: Callable[[], it.Record]      # the trace cartridge's save
    restart: Callable[[], None]          # delete the save, start the cartridge again
    say: Callable[[str], None] = print
    step_seconds: float = DEFAULT_STEP_SECONDS
    poll: float = POLL_SECONDS
    sleep: Callable[[float], None] = time.sleep
    clock: Callable[[], float] = time.monotonic
    log: list[str] = field(default_factory=list)
    steady_since: tuple[int, float] | None = None

    def wait(self, what: str, check: Callable[[], object]):
        """Call check until it returns something true; HotplugError after
        step_seconds."""
        deadline = self.clock() + self.step_seconds
        while True:
            found = check()
            if found:
                return found
            if self.clock() >= deadline:
                raise HotplugError(f"timed out after {self.step_seconds:g} s waiting for {what}")
            self.sleep(self.poll)

    def events(self) -> list[it.Event]:
        record = self.record()
        if record.events_seen > it.MAX_EVENTS:
            raise RecordFull(f"the cartridge saw {record.events_seen} events, more than the "
                               f"{it.MAX_EVENTS} it keeps: do not move a mouse during the check")
        return [e for e in record.events if is_input(e)]


def steady_press(board: Board) -> list[it.Event] | None:
    """The events, when the last one is a press that has not changed for
    STEADY_SECONDS. A mouse nudge also changes the axes, but they return to
    0 within two 25 ms windows, so it never stays."""
    try:
        events = board.events()
    except RecordFull:
        # Nothing that matters happened yet: start the record again.
        board.restart()
        board.steady_since = None
        return None
    if not events or not is_held(events[-1]):
        board.steady_since = None
        return None
    if board.steady_since is None or board.steady_since[0] != len(events):
        board.steady_since = (len(events), board.clock())
        return None
    return events if board.clock() - board.steady_since[1] >= STEADY_SECONDS else None


def run_cycle(board: Board, number: int, expected: Counter) -> None:
    """One unplug and replug; raises HotplugError or TooEarly."""
    board.restart()
    board.say(f"cycle {number}: hold a button or a direction on the device, and keep holding")
    held = board.wait("a press held for a second", lambda: steady_press(board))
    press = held[-1]
    count = len(held)
    disconnects = int(board.status().get("disconnects", 0))
    board.say(f"cycle {number}: read {event_text(press)}; keep holding it and unplug the device")

    def unplugged():
        events = board.events()
        status = board.status()
        if int(status.get("disconnects", 0)) > disconnects:
            return status
        if len(events) > count and is_released(events[-1]):
            raise TooEarly()
        return None

    status = board.wait("the disconnection", unplugged)
    board.sleep(0.5)
    after = board.events()[count:]
    if not after:
        raise HotplugError(f"cycle {number}: no release recorded after the disconnection")
    if not is_released(after[-1]):
        raise HotplugError(f"cycle {number}: after the disconnection the cartridge reads "
                           f"{event_text(after[-1])}, not a release")
    if len(after) != 1:
        raise HotplugError(f"cycle {number}: {len(after)} changes recorded at the disconnection "
                           f"({', '.join(event_text(e) for e in after)}), expected the release only")
    board.say(f"cycle {number}: released at the unplug ({event_text(after[-1])}); "
              f"{describe(interface_kinds(status))} still open; plug the device back in")

    connects = int(status.get("connects", 0))
    board.wait("the same interfaces to open again",
               lambda: (lambda s: int(s.get("connects", 0)) > connects
                        and interface_kinds(s) == expected and s)(board.status()))
    start = len(board.events())
    board.say(f"cycle {number}: {describe(expected)} open again; press a button and release it")

    def pressed_and_released():
        events = board.events()[start:]
        return any(is_held(e) for e in events) and events and is_released(events[-1]) and events

    events = board.wait("a press and a release", pressed_and_released)
    press = next(e for e in events if is_held(e))
    board.say(f"cycle {number}: passed, read {event_text(press)} after the replug")
    board.log.append(f"cycle {number}: release at unplug, {describe(expected)} again, "
                     f"{event_text(press)} after replug")


def run_check(board: Board, cycles: int) -> dict:
    """The whole check; returns a summary, raises HotplugError on a failure."""
    def plugged():
        status = board.status()
        if not status.get("usb_hid"):
            raise HotplugError("the firmware has no USB HID host (ESP32-P4 with CONFIG_PRG32_USB_HID only)")
        if "interfaces" not in status:
            raise HotplugError("this firmware does not list its USB interfaces "
                               "(firmware before Phase E increment 11)")
        return int(status.get("devices", 0)) > 0 and status

    board.say("plug in the USB device to test")
    before = board.wait("a USB HID device", plugged)
    expected = interface_kinds(before)
    board.say(f"open: {describe(expected)}")
    done = 0
    repeated = 0
    while done < cycles:
        try:
            run_cycle(board, done + 1, expected)
            done += 1
        except TooEarly:
            repeated += 1
            if repeated > 2 * cycles:
                raise HotplugError("the button was let go before the unplug too often")
            board.say("the button was let go before the unplug: this cycle starts again")
            board.wait("the device to be plugged in",
                       lambda: interface_kinds(board.status()) == expected)
    after = board.status()
    failed = int(after.get("failed", 0)) - int(before.get("failed", 0))
    summary = {
        "cycles": done,
        "repeated": repeated,
        "interfaces": dict(expected),
        "connects": int(after.get("connects", 0)) - int(before.get("connects", 0)),
        "disconnects": int(after.get("disconnects", 0)) - int(before.get("disconnects", 0)),
        "failed": failed,
        "ignored": int(after.get("ignored", 0)) - int(before.get("ignored", 0)),
        "log": board.log,
    }
    if failed:
        raise HotplugError(f"{failed} USB HID open or start failure(s) during the check")
    return summary


def input_hotplug_cli(args: argparse.Namespace) -> None:
    from prg32.save.prg32sav import unpack
    from prg32.utilities.logging import log_info, log_ok

    transport = it.HttpTransport(args.url, float(args.timeout))
    transport.prepare()
    if args.cartridge:
        cartridge = args.cartridge
    else:
        cartridge = it.build_trace_cartridge(it.ROOT / "build" / "input-trace" / "input-trace.prg32")
    log_info(f"uploading the input trace cartridge to {args.slot} (it replaces that slot's cartridge)")
    transport.delete_save()
    transport.upload_and_run(open(cartridge, "rb").read(), args.slot)
    first = [True]

    def restart() -> None:
        if first[0]:
            first[0] = False
        else:
            transport.delete_save()
            transport.run_slot(args.slot)
        it._wait_started(transport, 15.0)

    board = Board(status=lambda: fetch(args.url, float(args.timeout)),
                  record=lambda: it.parse_record(unpack(transport.export_save()).payload),
                  restart=restart, say=log_info, step_seconds=float(args.step_seconds))
    try:
        summary = run_check(board, int(args.cycles))
    except HotplugError as exc:
        raise SystemExit(f"USB hotplug FAILED: {exc}") from exc
    finally:
        if not args.keep_save:
            try:
                transport.delete_save()
            except SystemExit:
                pass
    log_ok(f"USB hotplug: {summary['cycles']} cycles passed ({describe(Counter(summary['interfaces']))}); "
           f"{summary['disconnects']} disconnections, {summary['connects']} connections, "
           f"{summary['failed']} failures, {summary['repeated']} cycles repeated")


def add_input_hotplug_command(subparsers) -> argparse.ArgumentParser:
    p = subparsers.add_parser(
        "input-hotplug",
        help="unplug a USB device while a button is held and plug it back in, "
             "checking the release and the reconnection (you handle the cable)")
    p.add_argument("--url", required=True, help="Device HTTP URL")
    p.add_argument("--slot", default="cart7",
                   help="Slot for the input trace cartridge (overwritten; default cart7)")
    p.add_argument("--cycles", type=int, default=DEFAULT_CYCLES,
                   help=f"Unplug and replug this many times (default {DEFAULT_CYCLES})")
    p.add_argument("--step-seconds", type=float, default=DEFAULT_STEP_SECONDS,
                   help=f"How long to wait for each step (default {DEFAULT_STEP_SECONDS:g})")
    p.add_argument("--cartridge", help="An input trace cartridge already built")
    p.add_argument("--keep-save", action="store_true", help="Keep the cartridge's save")
    p.add_argument("--timeout", type=float, default=10.0, help="HTTP response timeout")
    p.set_defaults(func=input_hotplug_cli)
    return p
