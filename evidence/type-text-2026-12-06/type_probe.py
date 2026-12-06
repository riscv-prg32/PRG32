"""The device protocol's TYPE message (Phase E increment 5) on a running PRG32.

Usage (repository root), with the probe cartridge of increment 3 built from
evidence/read-key-2026-12-05/read_key_probe.c:
  python3 evidence/type-text-2026-12-06/type_probe.py --cartridge read_key_probe.prg32 \
      [--protocol socket://127.0.0.1:5555 | --protocol <serial port>] [--slot cart0]

1. HELLO lists the "type" capability.
2. Queue without a reader: before the probe starts, whatever runs (the setup
   menu, or a cartridge that never calls prg32_read_key) leaves typed keys in
   the queue; 32 characters are accepted and one more is refused with "typed
   keys not read yet". Reported, not required: a running cartridge that reads
   keys empties the queue.
3. Uploads and runs the probe in --slot (a cartridge load empties the queue).
4. Sends requests the firmware must refuse, each with no key typed.
5. Types control keys and a 40-character text (two requests) with the SDK.
6. Exports the probe's save slot 0, compares the characters it read with the
   ones typed (the refused requests add none), and deletes the save.
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

MAGIC = 0x31594B52  # 'RKY1', read_key_probe.c
TEXTS = ["Hello, PRG32!\n\t\b\x1b\x7f~ 09",
         "The quick brown fox jumps over 13 dogs.\n"]
REFUSED = [  # (raw payload, error the firmware must answer)
    (b"not json", "invalid type request"),
    (b"{}", "missing text"),
    (json.dumps({"text": ""}).encode(), "missing text"),
    (json.dumps({"text": 5}).encode(), "missing text"),
    (json.dumps({"text": "x" * 33}).encode(), "text too long"),
    (json.dumps({"text": "café"}).encode(), "cannot type character 0xc3"),
    (json.dumps({"text": "a\rb"}).encode(), "cannot type character 0x0d"),
]


def raw(client, payload: bytes) -> dict:
    from prg32.usb_protocol import TYPE
    return json.loads(client.request(TYPE, payload).payload.decode("utf-8"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--protocol", default="socket://127.0.0.1:5555")
    parser.add_argument("--slot", default="cart0")
    args = parser.parse_args()
    from prg32.save.prg32sav import unpack
    from prg32.usb_protocol import (TYPE_QUEUE_FULL, ProtocolClient, hello, open_stream,
                                    save_delete, save_export, type_text, upload_cartridge)
    stream = open_stream(args.protocol, 115200, 0.2)
    client = ProtocolClient(stream, timeout=10.0)
    ok = True

    info = hello(client)
    has_type = "type" in info.get("capabilities", [])
    print(f"HELLO target={info.get('target')} firmware={info.get('firmware')} type capability: {has_type}")
    ok &= has_type

    first = raw(client, json.dumps({"text": "q" * 32}).encode())
    second = raw(client, json.dumps({"text": "q"}).encode())
    if first.get("ok") and second.get("error") == TYPE_QUEUE_FULL:
        print(f"queue without a reader: 32 accepted (pending {first.get('pending')}), "
              f"33rd refused: {second.get('error')!r}")
    else:
        print(f"queue without a reader: not checked (something read the keys): {first} {second}")

    reply = upload_cartridge(client, "read-key-probe", Path(args.cartridge).read_bytes(),
                             args.slot, command="run")
    print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    time.sleep(1.5)

    for payload, error in REFUSED:
        answer = raw(client, payload)
        good = answer.get("ok") is False and answer.get("error") == error
        ok &= good
        print(f"refused {payload[:24]!r:28s} -> {answer.get('error')!r} {'ok' if good else 'EXPECTED ' + error}")

    expected: list[int] = []
    for text in TEXTS:
        typed = type_text(client, text)
        print(f"typed {typed} characters: {text!r}")
        ok &= typed == len(text)
        expected += [10 if c == "\n" else ord(c) for c in text]
        time.sleep(0.5)
    time.sleep(1.0)

    payload = unpack(save_export(client, "name:read-key-probe", 0)).payload
    magic, count = struct.unpack_from("<II", payload)
    keys = list(struct.unpack_from(f"<{min(count, 64)}H", payload, 24))
    print(f"magic {magic:08x} count {count}")
    print("read:     " + " ".join(str(k) for k in keys))
    print("expected: " + " ".join(str(k) for k in expected))
    ok &= magic == MAGIC and count == len(expected) and keys == expected
    print("RESULT: " + ("all as expected" if ok else "DIFFER"))
    print(f"save deleted: {save_delete(client, 'name:read-key-probe', 0)}")
    stream.close()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
