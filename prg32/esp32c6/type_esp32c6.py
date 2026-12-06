"""Type text on a running PRG32: the device protocol's TYPE message, or
``POST /api/type`` over HTTP (``--url``).

The characters go to prg32_read_key(), as if typed on a keyboard, on every
target: the ESP32-C6, the ESP32-P4, and QEMU. They press no controller
button (``key`` does that). See docs/software/usb_protocol.md#type-messages
and docs/software/api.md#typed-text.
"""

from __future__ import annotations

import argparse
import json
import urllib.error
import urllib.request
from typing import Callable

from prg32.usb_protocol import ProtocolClient, open_stream, require_type, type_text, type_text_with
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


def http_type_sender(url: str, timeout: float = 10.0) -> Callable[[str], dict]:
    """A sender for type_text_with(): one POST /api/type per piece. A refusal
    (HTTP 400) is returned as {"ok": false, "error": <its text>}, so a full
    queue is sent again as over the device protocol."""
    endpoint = url.rstrip("/") + "/api/type"

    def send(chunk: str) -> dict:
        body = json.dumps({"text": chunk}, separators=(",", ":")).encode("utf-8")
        request = urllib.request.Request(endpoint, data=body, method="POST",
                                         headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=timeout) as response:
                return json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            if exc.code == 404:
                raise SystemExit("this PRG32 firmware has no POST /api/type "
                                 "(firmware before Phase E increment 9)") from exc
            if exc.code == 400:
                return {"ok": False, "error": exc.read().decode("utf-8", "replace").strip()}
            raise SystemExit(f"typing failed: HTTP {exc.code}") from exc
        except (urllib.error.URLError, OSError) as exc:
            raise SystemExit(f"typing failed: {exc}") from exc
        except json.JSONDecodeError as exc:
            raise SystemExit("device returned invalid JSON for POST /api/type") from exc

    return send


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
    if getattr(args, "url", None):
        typed = type_text_with(http_type_sender(args.url, float(args.timeout)), text,
                               wait=float(args.wait))
        log_ok(f"typed {typed} character(s)")
        return
    if getattr(args, "port_required", False) and not args.port:
        raise SystemExit("give --port (the board's USB-UART bridge) or --url")
    port = resolve_port(args.port)
    client = ProtocolClient(open_stream(port, int(args.baud), float(args.timeout)), float(args.timeout))
    try:
        require_type(client)
        typed = type_text(client, text, wait=float(args.wait))
    finally:
        client.close()
    log_ok(f"typed {typed} character(s)")
