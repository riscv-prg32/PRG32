"""POST /api/type (Phase E increment 9) on a board reached only over HTTP.

The attached ESP32-C6 (pcb1 firmware) has no working device protocol port, so
this probe does everything over HTTP:
  python3 evidence/type-http-2026-12-06/type_http_probe_c6.py --url http://<board> \
      --cartridge build/input-trace/input-trace.prg32 --slot cart5 --screenshot shot.bmp

1. GET /api lists POST /api/type.
2. With the setup menu in front (no reader), 32 characters are accepted and
   the 33rd refused with "typed keys not read yet".
3. The input trace cartridge is uploaded (POST /api/games?slot=, which
   overwrites the slot) and run (POST /api/games/select): the load empties the
   queue.
4. Malformed requests are refused with HTTP 400 and their texts.
5. 51 characters are typed with type_text_with(): more than the 32-key queue
   holds, so they go in only if the cartridge reads them. The trace cartridge
   then shows SCORE 40 (a 40-character line ended by Enter), EVENTS 51, and the
   line "C6 HTTP ok"; the screenshot is saved for checking by eye.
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

TEXT = "a" * 40 + "\n" + "C6 HTTP ok"


def request(url: str, path: str, body: bytes | None = None,
            kind: str = "application/json") -> tuple[int, bytes]:
    req = urllib.request.Request(url + path, data=body, method="POST" if body is not None else "GET",
                                 headers={"Content-Type": kind})
    try:
        with urllib.request.urlopen(req, timeout=30) as response:
            return response.status, response.read()
    except urllib.error.HTTPError as exc:
        return exc.code, exc.read()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--url", required=True)
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--slot", default="cart5")
    parser.add_argument("--screenshot", required=True)
    args = parser.parse_args()
    from prg32.esp32c6.type_esp32c6 import http_type_sender
    from prg32.usb_protocol import type_text_with
    url = args.url.rstrip("/")
    failures = 0

    def check(label: str, ok: bool, detail: str) -> None:
        nonlocal failures
        failures += 0 if ok else 1
        print(f"{'PASS' if ok else 'FAIL'} {label}: {detail}")

    def post_type(body: bytes) -> tuple[int, str]:
        status, reply = request(url, "/api/type", body)
        return status, reply.decode().strip()

    status, body = request(url, "/api")
    listed = [e for e in json.loads(body)["endpoints"] if e["path"] == "/api/type"]
    check("index", listed == [{"method": "POST", "path": "/api/type", "available": True}], str(listed))

    status, body = post_type(json.dumps({"text": "q" * 32}).encode())
    check("32 characters with no reader", status == 200, f"{status} {body}")
    status, body = post_type(json.dumps({"text": "q"}).encode())
    check("33rd character refused", (status, body) == (400, "typed keys not read yet"), f"{status} {body}")

    status, body = request(url, f"/api/games?slot={args.slot}", Path(args.cartridge).read_bytes(),
                           "application/octet-stream")
    check("upload", status == 200, f"{status} {body.decode()[:80]}")
    status, body = request(url, f"/api/games/select?slot={args.slot}", b"")
    check("run", status == 200, f"{status} {body.decode()[:80]}")
    time.sleep(3.0)

    for label, body_bytes, expected in (
        ("invalid JSON", b"{text", "invalid type request"),
        ("no text", b'{"text":""}', "missing text"),
        ("not a string", b'{"text":5}', "missing text"),
        ("33 characters", json.dumps({"text": "x" * 33}).encode(), "text too long"),
        ("a bell", b'{"text":"a\\u0007"}', "cannot type character 0x07"),
        ("non-ASCII", json.dumps({"text": "café"}).encode(), "cannot type character 0xc3"),
        ("body too long", json.dumps({"text": "y" * 300}).encode(), "type request too long"),
    ):
        status, body = post_type(body_bytes)
        check(f"refused: {label}", (status, body) == (400, expected), f"{status} {body}")

    typed = type_text_with(http_type_sender(url), TEXT, wait=10.0)
    check("typed over HTTP, more than the queue holds", typed == len(TEXT),
          f"{typed} of {len(TEXT)} characters")
    time.sleep(1.5)
    status, shot = request(url, "/api/screenshot.bmp")
    Path(args.screenshot).write_bytes(shot)
    check("screenshot", status == 200 and shot[:2] == b"BM", f"{status}, {len(shot)} bytes: "
          "expect SCORE 40, EVENTS 51, line 'C6 HTTP ok'")
    print("ALL PASS" if failures == 0 else f"{failures} FAILED")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
