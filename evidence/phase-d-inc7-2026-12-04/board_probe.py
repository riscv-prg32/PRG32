"""Phase D increment 7 on a board: schedule_probe.prg32 through the firmware.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_probe.py --cartridge schedule_probe.prg32 --http http://<board>
                         --slot <slot> [--protocol <serial port>]

With --protocol (ESP32-P4) the cartridge is uploaded and run over the device
protocol and its save slot 0 is exported, decoded, and deleted. Without it (an
ESP32-C6 whose native USB port is not available) it is uploaded and run over
HTTP. In both cases /api/runtime is read 5 s after the start: the counters
scheduled_late and scheduled_refused. The board's address is not printed.
"""
from __future__ import annotations

import argparse
import json
import struct
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from prg32.usb_protocol import (  # noqa: E402
    ProtocolClient, open_stream, save_delete, save_export, upload_cartridge)
from prg32.save.prg32sav import unpack  # noqa: E402


def runtime(url: str) -> dict:
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        return json.loads(reply.read().decode())


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--http", required=True)
    parser.add_argument("--slot", required=True)
    parser.add_argument("--protocol")
    args = parser.parse_args()
    data = Path(args.cartridge).read_bytes()
    print(f"firmware ABI hash {runtime(args.http).get('cart_abi_hash')}")
    client = None
    if args.protocol:
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
        reply = upload_cartridge(client, "schedule-probe", data, args.slot, command="run")
        print(f"upload+run over the protocol: running={reply.get('running')}")
    else:
        up = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", args.cartridge,
                             "--url", args.http, "--slot", args.slot, "--command", "run"],
                            capture_output=True, text=True, cwd=ROOT)
        run = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", args.http,
                              "--slot", args.slot], capture_output=True, text=True, cwd=ROOT)
        print(f"upload+run over HTTP: upload exit {up.returncode}, run exit {run.returncode}")
    time.sleep(5.0)
    state = runtime(args.http)
    audio, cart = state["audio"], state["cart"]
    print(f"runtime: cart {cart['name']} loaded {cart['loaded']}; scheduled_late "
          f"{audio.get('scheduled_late')} scheduled_refused {audio.get('scheduled_refused')} "
          f"notes_dropped {audio['notes_dropped']} underruns {audio['underruns']}")
    if client is not None:
        payload = unpack(save_export(client, "name:schedule-probe", 0)).payload
        v = struct.unpack("<IIi4iIIIIII", payload)
        print(f"save: magic {v[0]:08x} accepted {v[1]} refused {v[2]} queued {list(v[3:7])} "
              f"clock +{v[8] - v[7]} ms over 90 frames; free {v[9]} late {v[10]} "
              f"queue_full {v[11]} dropped {v[12]}")
        print(f"save deleted: {save_delete(client, 'name:schedule-probe', 0)}")
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
