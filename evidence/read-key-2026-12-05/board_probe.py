"""prg32_read_key and prg32_read_mouse (ABI 1.16) on a board, by hand: board_probe.prg32.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_probe.py --protocol <port> --start --cartridge board_probe.prg32 --slot <slot>
  (type and use the mouse on the board)
  python3 board_probe.py --protocol <port> --finish

--start uploads and runs the probe over the device protocol. --finish exports,
decodes, and deletes the probe's save slot 0: the characters prg32_read_key()
returned, and what prg32_read_mouse() returned (connected, movement totals,
wheel notches each way, buttons ever down, largest movement in one call).
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

HEADER = "<IIIIiiiiiIii"
FIELDS = ("magic key_count mouse_seen mouse_motion_reads sum_dx sum_dy sum_wheel wheel_up "
          "wheel_down buttons_seen max_abs_dx max_abs_dy").split()
BUTTONS = ["LEFT", "RIGHT", "MIDDLE", "BACK", "FORWARD"]
NAMES = {8: "<BACKSPACE>", 9: "<TAB>", 10: "<ENTER>", 27: "<ESC>", 127: "<DELETE>"}


def decode(payload: bytes) -> str:
    values = dict(zip(FIELDS, struct.unpack_from(HEADER, payload)))
    size = struct.calcsize(HEADER)
    keys = struct.unpack_from(f"<{min(values['key_count'], 96)}H", payload, size)
    text = "".join(NAMES.get(k, chr(k) if 32 <= k < 127 else f"<{k}>") for k in keys)
    buttons = [name for bit, name in enumerate(BUTTONS) if values["buttons_seen"] >> bit & 1]
    return (f"magic {values['magic']:08x}\n"
            f"keys {values['key_count']}: {text}\n"
            f"key codes: {' '.join(str(k) for k in keys)}\n"
            f"mouse connected {values['mouse_seen']}; reads with movement "
            f"{values['mouse_motion_reads']}; total dx {values['sum_dx']} dy {values['sum_dy']}; "
            f"largest |dx| {values['max_abs_dx']} |dy| {values['max_abs_dy']} in one call\n"
            f"wheel total {values['sum_wheel']} (up {values['wheel_up']}, down "
            f"{values['wheel_down']}); buttons ever down: {', '.join(buttons) or 'none'}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--protocol", required=True)
    parser.add_argument("--start", action="store_true")
    parser.add_argument("--finish", action="store_true")
    parser.add_argument("--cartridge")
    parser.add_argument("--slot")
    args = parser.parse_args()
    from prg32.usb_protocol import ProtocolClient, open_stream, save_delete, save_export, \
        upload_cartridge
    client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=20.0)
    try:
        if args.start:
            reply = upload_cartridge(client, "read-key-board-probe",
                                     Path(args.cartridge).read_bytes(), args.slot, command="run")
            print(f"upload+run over the protocol: running={reply.get('running')} "
                  f"slot={reply.get('slot')}")
        if args.finish:
            from prg32.save.prg32sav import unpack
            payload = unpack(save_export(client, "name:read-key-board-probe", 0)).payload
            print(decode(payload))
            print(f"save deleted: {save_delete(client, 'name:read-key-board-probe', 0)}")
    finally:
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
