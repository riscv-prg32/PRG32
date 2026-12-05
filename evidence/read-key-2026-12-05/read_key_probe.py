"""prg32_read_key and prg32_read_mouse (ABI 1.16) on QEMU: read_key_probe.prg32 through the firmware.

Usage (repository root, QEMU running with `python3 -m prg32 qemu run`):
  python3 evidence/read-key-2026-12-05/read_key_probe.py --cartridge read_key_probe.prg32

Uploads and runs the probe over the device protocol (cart0), sends raw
keyboard bytes on the same socket, as the computer's keyboard does through
QEMU's serial port (bytes outside a protocol frame are keyboard input), then
exports, decodes, and deletes the probe's save slot 0 and compares the
characters it read with the expected ones, and the probe's prg32_read_mouse
calls with QEMU's "no mouse" (0, struct zeroed).
"""
from __future__ import annotations

import argparse
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

# (bytes sent, characters prg32_read_key should return), sent 0.3 s apart.
STEPS = [
    (b"Hello, PRG32!", [ord(c) for c in "Hello, PRG32!"]),
    (b"\r", [10]),                # Return -> PRG32_KEY_ENTER
    (b"\r\n", [10]),              # a CR LF pair counts once
    (b"\x7f", [8]),               # Delete -> PRG32_KEY_BACKSPACE
    (b"\t", [9]),                 # Tab
    (b"\x1b[A\x1b[D", []),        # arrow keys: buttons, no characters
    (b"\x1b", [27]),              # a lone Escape, typed after its 40 ms timeout
    (b"~ 09", [ord(c) for c in "~ 09"]),
]
MAGIC = 0x31594B52  # 'RKY1'


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--protocol", default="socket://127.0.0.1:5555")
    args = parser.parse_args()
    from prg32.save.prg32sav import unpack
    from prg32.usb_protocol import (ProtocolClient, open_stream, save_delete,
                                    save_export, upload_cartridge)
    stream = open_stream(args.protocol, 115200, 0.2)
    client = ProtocolClient(stream, timeout=10.0)
    reply = upload_cartridge(client, "read-key-probe", Path(args.cartridge).read_bytes(),
                             "cart0", command="run")
    print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    time.sleep(1.5)
    expected: list[int] = []
    for data, keys in STEPS:
        stream.write(data)
        expected += keys
        time.sleep(0.3)
    time.sleep(1.0)
    payload = unpack(save_export(client, "name:read-key-probe", 0)).payload
    magic, count, calls_empty, mouse, mouse_null, zeroed = struct.unpack_from("<IIIiiI", payload)
    keys = list(struct.unpack_from(f"<{min(count, 64)}H", payload, 24))
    print(f"magic {magic:08x} count {count} first_call_none {calls_empty}")
    print(f"read_mouse(&m) {mouse} read_mouse(NULL) {mouse_null} m zeroed {zeroed}")
    print("read:     " + " ".join(str(k) for k in keys))
    print("expected: " + " ".join(str(k) for k in expected))
    ok = (magic == MAGIC and calls_empty == 1 and keys == expected
          and (mouse, mouse_null, zeroed) == (0, 0, 1))
    print("RESULT: " + ("all as expected" if ok else "DIFFER"))
    print(f"save deleted: {save_delete(client, 'name:read-key-probe', 0)}")
    stream.close()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
