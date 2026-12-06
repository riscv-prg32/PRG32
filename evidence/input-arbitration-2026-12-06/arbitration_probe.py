"""Input arbitration (Phase E increment 6) on QEMU: arbitration_probe.prg32 through the firmware.

Usage (repository root, QEMU running with `python3 -m prg32 qemu run`):
  python3 evidence/input-arbitration-2026-12-06/arbitration_probe.py --cartridge arbitration_probe.prg32

Uploads and runs the probe in cart0 over the device protocol, then presses
keys from two sources at once on the same socket: KEY messages (remote keys)
and raw keyboard bytes outside a frame (the QEMU keyboard, each byte holding
its key 120 ms, so a byte every 50 ms keeps it down). Exports the probe's
save slot 0 and compares the sequence of (buttons, axis_x, axis_y) values the
cartridge read with the expected one, then deletes the save.
"""
from __future__ import annotations

import argparse
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

MAGIC = 0x31425241  # 'ARB1'
LEFT, RIGHT, UP, DOWN, A = 0x001, 0x002, 0x004, 0x008, 0x010
FULL = 127
# The register and axes the cartridge must see, change by change.
EXPECTED = [
    (RIGHT, FULL, 0),          # 1. remote RIGHT
    (0, 0, 0),                 #    + QEMU keyboard LEFT ('a'): both cancel
    (RIGHT, FULL, 0),          #    keyboard released: RIGHT again
    (0, 0, 0),                 #    remote released
    (A, 0, 0),                 # 2. remote UP+DOWN+A, one source: only A
    (0, 0, 0),
    (LEFT | UP, -FULL, -FULL), # 3. remote LEFT+UP: a diagonal stays
    (0, 0, 0),
    (DOWN, 0, FULL),           # 4. remote DOWN
    (0, 0, 0),                 #    + QEMU keyboard UP ('w'): both cancel
    (DOWN, 0, FULL),           #    keyboard released
    (0, 0, 0),
]


def hold_keyboard(stream, byte: bytes, seconds: float) -> None:
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        stream.write(byte)
        time.sleep(0.05)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--protocol", default="socket://127.0.0.1:5555")
    args = parser.parse_args()
    from prg32.save.prg32sav import unpack
    from prg32.usb_protocol import (ProtocolClient, key_press, open_stream, save_delete,
                                    save_export, upload_cartridge)
    stream = open_stream(args.protocol, 115200, 0.2)
    client = ProtocolClient(stream, timeout=10.0)
    reply = upload_cartridge(client, "arbitration-probe", Path(args.cartridge).read_bytes(),
                             "cart0", command="run")
    print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    time.sleep(1.5)

    key_press(client, ["RIGHT"], 2000)
    time.sleep(0.5)
    hold_keyboard(stream, b"a", 0.6)
    time.sleep(1.6)
    key_press(client, ["UP", "DOWN", "A"], 400)
    time.sleep(0.8)
    key_press(client, ["LEFT", "UP"], 400)
    time.sleep(0.8)
    key_press(client, ["DOWN"], 2000)
    time.sleep(0.5)
    hold_keyboard(stream, b"w", 0.6)
    time.sleep(1.8)

    payload = unpack(save_export(client, "name:arbitration-probe", 0)).payload
    magic, count = struct.unpack_from("<II", payload)
    seen = [struct.unpack_from("<IIii", payload, 8 + 16 * i) for i in range(min(count, 48))]
    print(f"magic {magic:08x} changes {count}")
    for frame, buttons, ax, ay in seen:
        print(f"  frame {frame:5d} buttons {buttons:03x} axis_x {ax:4d} axis_y {ay:4d}")
    got = [(b, x, y) for _, b, x, y in seen]
    ok = magic == MAGIC and got == EXPECTED
    print("expected: " + " ".join(f"{b:03x}/{x}/{y}" for b, x, y in EXPECTED))
    print("RESULT: " + ("all as expected" if ok else "DIFFER"))
    print(f"save deleted: {save_delete(client, 'name:arbitration-probe', 0)}")
    stream.close()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
