"""Phase D increment 11 on a board: output rate, underruns, and audio-task CPU.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 rate_probe.py --http http://<board> --cartridge voices_probe.prg32 --slot <slot>
                        [--protocol <serial port>] [--seconds 20]

Three windows of --seconds, each between two reads of /api/runtime:
  idle     what the board runs before the probe (the menu or a cartridge);
  stress   increment 8's voices_probe.prg32, uploaded and run (over the device
           protocol with --protocol, the ESP32-P4; over HTTP without it, an
           ESP32-C6 whose native USB port is not available), every voice
           playing a filtered pulse note;
  load     the same with a second host thread fetching /api/screenshot.bmp
           back to back, which makes the main loop's frames wait for the
           HTTP task (the starvation that once buzzed the C6's speaker).
For each window: engine frames and output buffers per host second, with the
bounds the request times allow (the output rate is buffers x 128 per second),
the underruns added, and the audio task's share of one core (render_us
difference over the elapsed time, modulo 2^32) and its longest buffer. With
--protocol the probe's save is deleted afterwards. The board's address is not
printed.
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from prg32.usb_protocol import (  # noqa: E402
    ProtocolClient, open_stream, save_delete, upload_cartridge)

MIX_FRAMES = 128


def runtime_window(url: str) -> tuple[dict, float, float]:
    """/api/runtime and the host times the request started and ended."""
    start = time.monotonic()
    with urllib.request.urlopen(url + "/api/runtime", timeout=10) as reply:
        body = json.loads(reply.read().decode())
    return body, start, time.monotonic()


def measure(url: str, label: str, seconds: float) -> None:
    first, a0, a1 = runtime_window(url)
    time.sleep(seconds)
    second, b0, b1 = runtime_window(url)
    a, b = first["audio"], second["audio"]
    if "render_us" not in b:
        print(f"{label}: runtime has no render_us: firmware older than increment 11")
        return
    frames = b["engine_frames"] - a["engine_frames"]
    buffers = b["output_buffers"] - a["output_buffers"]
    mid = ((b0 + b1) - (a0 + a1)) / 2.0
    busy = (b["render_us"] - a["render_us"]) % (1 << 32)
    print(f"{label}: cart {second['cart']['name'] or '-'} loaded {second['cart']['loaded']}; "
          f"output_rate {b['output_rate']} task_core {b['task_core']} voices {b['voices']}")
    print(f"  {mid:.2f} s: engine frames per host second {frames / mid:.0f} "
          f"(bounds {frames / (b1 - a0):.0f}-{frames / (b0 - a1):.0f}); output buffers {buffers}, "
          f"{buffers * MIX_FRAMES / mid:.0f} output frames per host second "
          f"(bounds {buffers * MIX_FRAMES / (b1 - a0):.0f}-{buffers * MIX_FRAMES / (b0 - a1):.0f}); "
          f"requests {1000 * (a1 - a0):.0f} and {1000 * (b1 - b0):.0f} ms")
    print(f"  underruns +{b['underruns'] - a['underruns']} (total {b['underruns']}); audio task "
          f"rendering {100.0 * busy / (mid * 1e6):.2f}% of a core, {busy / max(buffers, 1):.0f} us "
          f"per buffer, longest buffer since boot {b['render_max_us']} us "
          f"(a buffer lasts {1e6 * MIX_FRAMES / b['output_rate']:.0f} us)")


def hammer(url: str, stop: threading.Event, counts: list[int]) -> None:
    while not stop.is_set():
        try:
            with urllib.request.urlopen(url + "/api/screenshot.bmp", timeout=10) as reply:
                reply.read()
            counts[0] += 1
        except OSError:
            counts[1] += 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--http", required=True)
    parser.add_argument("--cartridge", required=True)
    parser.add_argument("--slot", required=True)
    parser.add_argument("--protocol")
    parser.add_argument("--seconds", type=float, default=20.0)
    args = parser.parse_args()
    data = Path(args.cartridge).read_bytes()

    measure(args.http, "idle", args.seconds)

    client = None
    if args.protocol:
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
        reply = upload_cartridge(client, "voices-probe", data, args.slot, command="run")
        print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    else:
        up = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", args.cartridge,
                             "--url", args.http, "--slot", args.slot, "--command", "run"],
                            capture_output=True, text=True, cwd=ROOT)
        run = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", args.http,
                              "--slot", args.slot], capture_output=True, text=True, cwd=ROOT)
        print(f"upload+run over HTTP: upload exit {up.returncode}, run exit {run.returncode}")
    time.sleep(3.0)
    measure(args.http, "stress", args.seconds)

    stop = threading.Event()
    counts = [0, 0]
    worker = threading.Thread(target=hammer, args=(args.http, stop, counts), daemon=True)
    worker.start()
    time.sleep(1.0)
    measure(args.http, "load", args.seconds)
    stop.set()
    worker.join(timeout=15)
    print(f"  screenshots fetched during the load window and around it: {counts[0]}, "
          f"failed {counts[1]}")

    if client is not None:
        print(f"save deleted: {save_delete(client, 'name:voices-probe', 0)}")
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
