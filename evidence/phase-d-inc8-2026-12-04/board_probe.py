"""Phase D increment 8 on a board: voices_probe.prg32 through the firmware.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_probe.py --cartridge voices_probe.prg32 --http http://<board>
                         --slot <slot> [--protocol <serial port>] [--seconds 20]

Uploads and runs the probe (over the device protocol with --protocol, the
ESP32-P4; over HTTP without it, an ESP32-C6 whose native USB port is not
available). The probe leaves every voice playing a filtered pulse note; 3 s
after the start /api/runtime is read twice, --seconds apart: the voice count,
the reserve refusals, the engine frames per host second, and the underruns
in that window. With --protocol the probe's save slot 0 is exported, decoded
and deleted. The board's address is not printed.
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


def runtime(url: str) -> tuple[dict, float]:
    start = time.monotonic()
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        body = json.loads(reply.read().decode())
    end = time.monotonic()
    return body, (start + end) / 2.0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--http", required=True)
    parser.add_argument("--slot", required=True)
    parser.add_argument("--protocol")
    parser.add_argument("--seconds", type=float, default=20.0)
    args = parser.parse_args()
    data = Path(args.cartridge).read_bytes()
    before, _ = runtime(args.http)
    print(f"firmware ABI hash 0x{before.get('cart_abi_hash', 0):08x}; voices {before['audio'].get('voices')}")
    client = None
    if args.protocol:
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
        reply = upload_cartridge(client, "voices-probe", data, args.slot, command="run")
        print(f"upload+run over the protocol: running={reply.get('running')}")
    else:
        up = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", args.cartridge,
                             "--url", args.http, "--slot", args.slot, "--command", "run"],
                            capture_output=True, text=True, cwd=ROOT)
        run = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", args.http,
                              "--slot", args.slot], capture_output=True, text=True, cwd=ROOT)
        print(f"upload+run over HTTP: upload exit {up.returncode}, run exit {run.returncode}")
    time.sleep(3.0)
    first, t_first = runtime(args.http)
    time.sleep(args.seconds)
    second, t_second = runtime(args.http)
    a, b = first["audio"], second["audio"]
    rate = (b["engine_frames"] - a["engine_frames"]) / (t_second - t_first)
    print(f"runtime: cart {second['cart']['name']} loaded {second['cart']['loaded']}; voices {b['voices']}; "
          f"reserve_refused {b['reserve_refused']} voices_stolen {b['voices_stolen']} "
          f"notes_dropped {b['notes_dropped']}")
    print(f"every voice playing, {t_second - t_first:.2f} s: {rate:.0f} engine frames per host second; "
          f"output buffers +{b['output_buffers'] - a['output_buffers']}; "
          f"underruns +{b['underruns'] - a['underruns']} (total {b['underruns']})")
    if client is not None:
        payload = unpack(save_export(client, "name:voices-probe", 0)).payload
        v = struct.unpack("<IIiiIi3iIIIII", payload)
        print(f"save: magic {v[0]:08x} voices {v[1]} reserve(2,1) {v[2]} reserve(sfx,voices+1) {v[3]} "
              f"music_full {v[4]} reserve(sfx,2) {v[5]} play_sample x3 {list(v[6:9])} music {v[9]} "
              f"sfx {v[10]} stolen {v[11]} reserved {v[12]} stress_voices {v[13]}")
        print(f"save deleted: {save_delete(client, 'name:voices-probe', 0)}")
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
