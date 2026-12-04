"""Phase D increment 9 on a board or QEMU: mod_probe.prg32 through the firmware.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_probe.py --cartridge mod_probe.prg32 --slot <slot>
                         [--protocol <serial port or socket URL>] [--http http://<board>]

Uploads and runs the probe over the device protocol with --protocol (the
ESP32-P4, QEMU), otherwise over HTTP (an ESP32-C6 whose native USB port is not
available). With --http, /api/runtime is polled every 50 ms for 16 s: the host
time at which mod_position first reaches order 1, order 2, and order 0 again
(the probe replays the song with the loop flag when it ends), against the
engine times the tick rules give for the demo song: order 1 at 3635 ms,
order 2 at 7170 ms, the end at 10599 ms. Then two reads 20 s apart give the
engine frames per host second and the underruns while the song loops. With
--protocol the probe's save slot 0 is exported, decoded and deleted. The
board's address is not printed.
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

ORDER_MS = {1: 3635, 2: 7170}
END_MS = 10599
FIELDS = ("magic voices cut_1000 cut_2000 position_idle play_reserved music_reserved "
          "refused_reserved play music position_start start_ms played_ms stolen overridden "
          "dropped replay").split()


def runtime(url: str) -> tuple[dict, float]:
    body, start, end = runtime_window(url)
    return body, (start + end) / 2.0


def runtime_window(url: str) -> tuple[dict, float, float]:
    """/api/runtime and the host times the request started and ended: the
    board read its counters somewhere in between."""
    start = time.monotonic()
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        body = json.loads(reply.read().decode())
    end = time.monotonic()
    return body, start, end


def follow(url: str, started: float) -> None:
    """Poll mod_position and print when each order is first seen."""
    seen: dict[str, float] = {}
    last = None
    deadline = started + 16.0
    while time.monotonic() < deadline:
        body, when = runtime(url)
        position = body["audio"].get("mod_position")
        if position is None:
            print("runtime has no mod_position: firmware older than increment 9")
            return
        if position != last:
            order = position >> 8 if position >= 0 else -1
            if order == 1 and "order1" not in seen:
                seen["order1"] = when
            if order == 2 and "order2" not in seen:
                seen["order2"] = when
            if "order2" in seen and order == 0 and "replay" not in seen:
                seen["replay"] = when
            last = position
        time.sleep(0.05)
    if {"order1", "order2", "replay"} <= seen.keys():
        o12 = (seen["order2"] - seen["order1"]) * 1000.0
        o2e = (seen["replay"] - seen["order2"]) * 1000.0
        print(f"host times: order 1 -> order 2 {o12:.0f} ms (engine {ORDER_MS[2] - ORDER_MS[1]}), "
              f"order 2 -> replay {o2e:.0f} ms (engine {END_MS - ORDER_MS[2]} + one cartridge "
              f"frame); polled every 50 ms")
    else:
        print(f"orders seen: {sorted(seen)}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--slot", required=True)
    parser.add_argument("--protocol")
    parser.add_argument("--http")
    parser.add_argument("--seconds", type=float, default=20.0)
    args = parser.parse_args()
    data = Path(args.cartridge).read_bytes()
    if args.http:
        before, _ = runtime(args.http)
        print(f"firmware ABI hash 0x{before.get('cart_abi_hash', 0):08x}; "
              f"voices {before['audio'].get('voices')}; mod_position {before['audio'].get('mod_position')}")
    client = None
    if args.protocol:
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
        reply = upload_cartridge(client, "mod-probe", data, args.slot, command="run")
        print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    else:
        up = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", args.cartridge,
                             "--url", args.http, "--slot", args.slot, "--command", "run"],
                            capture_output=True, text=True, cwd=ROOT)
        run = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", args.http,
                              "--slot", args.slot], capture_output=True, text=True, cwd=ROOT)
        print(f"upload+run over HTTP: upload exit {up.returncode}, run exit {run.returncode}")
    started = time.monotonic()
    if args.http:
        follow(args.http, started)
        first, a0, a1 = runtime_window(args.http)
        time.sleep(args.seconds)
        second, b0, b1 = runtime_window(args.http)
        a, b = first["audio"], second["audio"]
        frames = b["engine_frames"] - a["engine_frames"]
        t_first, t_second = (a0 + a1) / 2.0, (b0 + b1) / 2.0
        # A slow reply moves a midpoint: print the bounds the requests allow.
        rate = frames / (t_second - t_first)
        print(f"engine frames per host second between {frames / (b1 - a0):.0f} and "
              f"{frames / (b0 - a1):.0f} (requests {1000 * (a1 - a0):.0f} and "
              f"{1000 * (b1 - b0):.0f} ms)")
        print(f"runtime: cart {second['cart']['name']} loaded {second['cart']['loaded']}; "
              f"voices_stolen {b['voices_stolen']} voices_overridden {b['voices_overridden']} "
              f"notes_dropped {b['notes_dropped']} reserve_refused {b['reserve_refused']}")
        print(f"song looping, {t_second - t_first:.2f} s: {rate:.0f} engine frames per host second; "
              f"output buffers +{b['output_buffers'] - a['output_buffers']}; "
              f"underruns +{b['underruns'] - a['underruns']} (total {b['underruns']})")
    else:
        time.sleep(max(0.0, started + 13.0 - time.monotonic()))
    if client is not None:
        payload = unpack(save_export(client, "name:mod-probe", 0)).payload
        values = dict(zip(FIELDS, struct.unpack("<II ii I iII iII III II i", payload)))
        values["magic"] = f"{values['magic']:08x}"
        values["position_idle"] = f"{values['position_idle']:08x}"
        print("save: " + " ".join(f"{k} {v}" for k, v in values.items() if k != "start_ms"))
        print(f"played_ms - {END_MS} = {int(values['played_ms']) - END_MS} ms (one cartridge frame at most)")
        print(f"save deleted: {save_delete(client, 'name:mod-probe', 0)}")
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
