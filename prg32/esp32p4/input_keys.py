"""Typed keys from a USB keyboard on the ESP32-P4, checked key by key with a
person at the keyboard (Phase E increment 13).

The keyboard's letters, Shift symbols, Enter, Backspace and Tab were seen on
the board in increment 3; Escape, Delete, Caps Lock and the keypad were not.
This command runs the input trace cartridge (tests/input_trace/trace.c),
which records every character prg32_read_key() returns, and asks for the
keys one step at a time. For each step it waits for as many characters as
the step expects (and a second more, to see an extra one), then compares
them. A step that differs is reported and the next one is asked; the
command fails at the end if any did. Steps marked optional (the keypad) can
be skipped by pressing Space instead.

The symbol steps name the keys of a US layout, the only one PRG32 types
(docs/hardware/usb_keyboard_mouse.md#limits): the firmware sees which key is
pressed, not its label, so on another layout press the keys in their US
places or read the symbol steps as a check of Shift only. A key pressed late
shows up in the next step; read the steps' "read" columns together.

Caps Lock is tracked by PRG32, starting off when the keyboard is plugged in
(docs/hardware/usb_keyboard_mouse.md#typed-characters), so the Caps Lock
steps assume it is off at the start: unplug and replug the keyboard first if
it may be on. See docs/hardware/usb_keyboard_mouse.md#checking-the-keys.
"""

from __future__ import annotations

import argparse
import time
from dataclasses import dataclass
from typing import Callable

from prg32 import input_trace as it
from prg32.esp32p4.input_latency import fetch

DEFAULT_STEP_SECONDS = 120.0
SETTLE_SECONDS = 1.0
POLL_SECONDS = 0.3
SKIP = [ord(" ")]


@dataclass(frozen=True)
class Step:
    prompt: str
    expected: tuple[int, ...]
    optional: bool = False


def chars(text: str) -> tuple[int, ...]:
    return tuple(ord(c) for c in text)


STEPS = (
    Step("press Escape", (27,)),
    Step("press Delete (forward delete, Del or the key with the right-pointing arrow; "
         "not the Mac-style 'delete', which is Backspace)", (127,)),
    Step("press Caps Lock (it should then be on), then type q and 1", chars("Q1")),
    Step("hold Shift and type q (Caps Lock still on)", chars("q")),
    Step("press Caps Lock again (off), then type q", chars("q")),
    Step("type the keys ` \\ ; ' , . / of a US layout (no Shift)", chars("`\\;',./")),
    Step("hold Shift and type ` \\ ; ' of a US layout (Shift on all four)", chars('~|:"')),
    Step("press Tab, Backspace, Enter", (9, 8, 10)),
    Step("on the keypad (Num Lock on) type 1, /, then keypad Enter; "
         "with no keypad press Space instead", chars("1/\n"), optional=True),
)


def show(keys: list[int] | tuple[int, ...]) -> str:
    return " ".join(it.key_name(k) for k in keys) or "nothing"


@dataclass
class Keyboard:
    """What the check needs; functions, so tests can fake them."""
    keys: Callable[[], list[int]]     # every character the cartridge read, in order
    say: Callable[[str], None] = print
    step_seconds: float = DEFAULT_STEP_SECONDS
    settle: float = SETTLE_SECONDS
    poll: float = POLL_SECONDS
    sleep: Callable[[float], None] = time.sleep
    clock: Callable[[], float] = time.monotonic


def run_step(board: Keyboard, number: int, step: Step) -> dict:
    """Ask for one step and compare what was read."""
    start = len(board.keys())
    board.say(f"step {number}: {step.prompt}")
    want = len(step.expected)
    deadline = board.clock() + board.step_seconds
    while True:
        got = board.keys()[start:]
        if step.optional and got[:1] == SKIP:
            board.sleep(board.settle)
            return {"step": number, "prompt": step.prompt, "expected": show(step.expected),
                    "read": show(board.keys()[start:]), "result": "skipped"}
        if len(got) >= want:
            break
        if board.clock() >= deadline:
            return {"step": number, "prompt": step.prompt, "expected": show(step.expected),
                    "read": show(got), "result": "timed out"}
        board.sleep(board.poll)
    board.sleep(board.settle)
    got = board.keys()[start:]
    ok = tuple(got) == step.expected
    board.say(f"step {number}: read {show(got)}" + ("" if ok else f", expected {show(step.expected)}"))
    return {"step": number, "prompt": step.prompt, "expected": show(step.expected),
            "read": show(got), "result": "pass" if ok else "FAIL"}


def run_check(board: Keyboard, steps=STEPS) -> list[dict]:
    return [run_step(board, number, step) for number, step in enumerate(steps, 1)]


def input_keys_cli(args: argparse.Namespace) -> None:
    from prg32.save.prg32sav import unpack
    from prg32.utilities.logging import log_info, log_ok

    url = args.url.rstrip("/")
    status = fetch(url, float(args.timeout))
    if not status.get("usb_hid"):
        raise SystemExit("this firmware has no USB HID host (ESP32-P4 with CONFIG_PRG32_USB_HID only)")
    if not any(item.get("keyboard") for item in status.get("interfaces", [])):
        raise SystemExit("no USB keyboard is open on the board (plug one into port 1; "
                         "firmware before Phase E increment 11 does not say)")
    transport = it.HttpTransport(url, float(args.timeout))
    transport.prepare()
    cartridge = args.cartridge or it.build_trace_cartridge(
        it.ROOT / "build" / "input-trace" / "input-trace.prg32")
    log_info(f"uploading the input trace cartridge to {args.slot} (it replaces that slot's cartridge)")
    transport.delete_save()
    transport.upload_and_run(open(cartridge, "rb").read(), args.slot)
    it._wait_started(transport, 15.0)

    def keys() -> list[int]:
        record = it.parse_record(unpack(transport.export_save()).payload)
        if record.events_seen > it.MAX_EVENTS:
            raise SystemExit(f"the cartridge saw more than {it.MAX_EVENTS} events: "
                             "run the command again and do not move a mouse")
        return [e.key for e in record.events if e.kind == it.EVENT_KEY]

    board = Keyboard(keys=keys, say=log_info, step_seconds=float(args.step_seconds))
    try:
        results = run_check(board)
    finally:
        if not args.keep_save:
            try:
                transport.delete_save()
            except SystemExit:
                pass
    for result in results:
        print(f"{result['result']:9} step {result['step']}: expected {result['expected']}, "
              f"read {result['read']}")
    bad = [r for r in results if r["result"] not in ("pass", "skipped")]
    if bad:
        raise SystemExit(f"typed keys FAILED: {len(bad)} of {len(results)} steps")
    log_ok(f"typed keys: {len(results)} steps, "
           f"{sum(r['result'] == 'skipped' for r in results)} skipped")


def add_input_keys_command(subparsers) -> argparse.ArgumentParser:
    p = subparsers.add_parser(
        "input-keys",
        help="check the characters a USB keyboard types, key by key, while you press them")
    p.add_argument("--url", required=True, help="Device HTTP URL")
    p.add_argument("--slot", default="cart7",
                   help="Slot for the input trace cartridge (overwritten; default cart7)")
    p.add_argument("--step-seconds", type=float, default=DEFAULT_STEP_SECONDS,
                   help=f"How long to wait for each step (default {DEFAULT_STEP_SECONDS:g})")
    p.add_argument("--cartridge", help="An input trace cartridge already built")
    p.add_argument("--keep-save", action="store_true", help="Keep the cartridge's save")
    p.add_argument("--timeout", type=float, default=10.0, help="HTTP response timeout")
    p.set_defaults(func=input_keys_cli)
    return p
