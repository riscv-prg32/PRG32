"""Type text on a running PRG32 over the device protocol (TYPE message).

The characters go to prg32_read_key(), as if typed on a keyboard, on every
target: the ESP32-C6, the ESP32-P4, and QEMU. They press no controller
button (``key`` does that). See docs/software/usb_protocol.md#type-messages.
"""

from __future__ import annotations

import argparse

from prg32.usb_protocol import ProtocolClient, open_stream, require_type, type_text
from prg32.esp32c6.find_port import resolve_port
from prg32.utilities.logging import *

# Escapes for characters a shell argument cannot easily hold.
ESCAPES = {"n": "\n", "t": "\t", "b": "\b", "e": "\x1b", "\\": "\\"}


def decode_escapes(text: str) -> str:
    r"""Turn \n, \t, \b, \e (Escape), \\ and \xHH into their characters."""
    out = []
    index = 0
    while index < len(text):
        char = text[index]
        if char != "\\" or index + 1 == len(text):
            out.append(char)
            index += 1
            continue
        code = text[index + 1]
        if code in ESCAPES:
            out.append(ESCAPES[code])
            index += 2
        elif code == "x" and _is_hex(text[index + 2:index + 4]):
            out.append(chr(int(text[index + 2:index + 4], 16)))
            index += 4
        else:
            raise SystemExit(f"unknown escape \\{code} (use \\n, \\t, \\b, \\e, \\\\, or \\xHH)")
    return "".join(out)


def _is_hex(digits: str) -> bool:
    return len(digits) == 2 and all(d in "0123456789abcdefABCDEF" for d in digits)


def type_esp32c6(args: argparse.Namespace) -> None:
    text = " ".join(args.text)
    if args.escapes:
        text = decode_escapes(text)
    if args.enter:
        text += "\n"
    if not text:
        raise SystemExit("give the text to type, or --enter")
    if args.wait <= 0:
        raise SystemExit("--wait must be positive")
    port = resolve_port(args.port)
    client = ProtocolClient(open_stream(port, int(args.baud), float(args.timeout)), float(args.timeout))
    try:
        require_type(client)
        typed = type_text(client, text, wait=float(args.wait))
    finally:
        client.close()
    log_ok(f"typed {typed} character(s)")
