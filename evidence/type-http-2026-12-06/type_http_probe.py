"""POST /api/type (Phase E increment 9) through the firmware.

Usage (repository root, with ESP-IDF's Python for pyserial; the board's HTTP
server running, for example after it booted into setup):
  python3 evidence/type-http-2026-12-06/type_http_probe.py --url http://<board> \
      --protocol <P4 port> --slot cart5 --cartridge build/input-trace/input-trace.prg32
QEMU starts no HTTP server outside multiplayer and setup, so it is not a target.

1. Reads GET /api and checks that POST /api/type is listed.
2. With no cartridge reading keys, types 32 characters and checks that a
   33rd is refused with "typed keys not read yet".
3. Uploads and runs the input trace cartridge over the device protocol (the
   load empties the queue; it overwrites --slot).
4. Sends malformed requests and checks each refusal (HTTP 400 and its text).
5. Types text over HTTP with type_text_with(), longer than one request, and
   checks that the cartridge read every character in order, from its save.
The save is deleted at the end.
"""
from __future__ import annotations

import argparse
import json
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

TEXT = "Hello, PRG32!\tover HTTP\b\bhttp\nsecond line longer than one request\x1b\x7f\n"


def post(url: str, body: bytes) -> tuple[int, str]:
    request = urllib.request.Request(url + "/api/type", data=body, method="POST",
                                     headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(request, timeout=10) as response:
            return response.status, response.read().decode()
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read().decode().strip()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--url", required=True)
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--protocol", default="socket://127.0.0.1:5555")
    parser.add_argument("--slot", default="cart7")
    args = parser.parse_args()
    from prg32 import input_trace as it
    from prg32.esp32c6.type_esp32c6 import http_type_sender
    from prg32.usb_protocol import (ProtocolClient, open_stream, save_delete, type_text_with,
                                    upload_cartridge)
    url = args.url.rstrip("/")
    failures = 0

    def check(label: str, ok: bool, detail: str) -> None:
        nonlocal failures
        failures += 0 if ok else 1
        print(f"{'PASS' if ok else 'FAIL'} {label}: {detail}")

    with urllib.request.urlopen(url + "/api", timeout=10) as response:
        endpoints = json.loads(response.read())["endpoints"]
    listed = [e for e in endpoints if e["path"] == "/api/type"]
    check("index", listed == [{"method": "POST", "path": "/api/type", "available": True}], str(listed))

    status, body = post(url, json.dumps({"text": "q" * 32}).encode())
    check("32 characters with no reader", status == 200, f"{status} {body}")
    status, body = post(url, json.dumps({"text": "q"}).encode())
    check("33rd character refused", (status, body) == (400, "typed keys not read yet"), f"{status} {body}")

    client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
    try:
        save_delete(client, it.APP_ID, it.SAVE_SLOT)
        upload_cartridge(client, it.CARTRIDGE_NAME, Path(args.cartridge).read_bytes(), args.slot,
                         command="run")
        start = it._wait_started(client, 15.0)
        check("cartridge loaded, queue emptied", start.events_seen == 0, f"{start.events_seen} events")

        for label, body_bytes, expected in (
            ("invalid JSON", b"{text", "invalid type request"),
            ("no text", b'{"text":""}', "missing text"),
            ("not a string", b'{"text":5}', "missing text"),
            ("33 characters", json.dumps({"text": "x" * 33}).encode(), "text too long"),
            ("a bell", b'{"text":"a\\u0007"}', "cannot type character 0x07"),
            ("non-ASCII", json.dumps({"text": "café"}).encode(), "cannot type character 0xc3"),
            ("body too long", json.dumps({"text": "y" * 300}).encode(), "type request too long"),
        ):
            status, body = post(url, body_bytes)
            check(f"refused: {label}", (status, body) == (400, expected), f"{status} {body}")

        typed = type_text_with(http_type_sender(url), TEXT, wait=10.0)
        check("typed over HTTP", typed == len(TEXT), f"{typed} of {len(TEXT)} characters")
        time.sleep(1.0)
        record = it._settled_record(client)
        keys = "".join(chr(e.key) for e in record.events if e.kind == it.EVENT_KEY)
        check("read in order", keys == TEXT, f"{len(keys)} keys read, first refused request typed none")
        check("game state", it.check_state(record) == [], f"text {record.state.text!r}, "
              f"submits {record.state.submits}")
        save_delete(client, it.APP_ID, it.SAVE_SLOT)
    finally:
        client.close()
    print("ALL PASS" if failures == 0 else f"{failures} FAILED")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
