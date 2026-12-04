"""Phase D increments 1 to 6 checked on a board (evidence/phase-d-boards-2026-12-04).

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_check.py --console <serial port> --http http://<board>
                         [--protocol] --slot cart7 --cartridges <dir> --out <dir>

The console port is read the whole time and every byte is timestamped on the
host. With --protocol the cartridges are uploaded and run over the device
protocol on that same port, and the probes' save slot is exported; without it
(an ESP32-C6 whose native USB port is not available) they are uploaded and run
over HTTP, and only the console and /api/runtime are read.

Checks, in order:
  1. Logical audio clock (increments 1 and 4): tempo_probe.prg32 run three
     times; the 20.000 s track from "PLAY_TRACK SUCCESS" to "TRACKER STOPPED".
  2. Engine rate and output counters (increment 2): /api/runtime read twice,
     10 s apart, while the track plays: engine frames per second of host time,
     the output rate, and the underruns in that time.
  3. 16-bit samples (increment 5): pcm16_probe.prg32 (requires audio_pcm16)
     loads and runs; with --protocol its save gives the two channels.
  4. Buses and lost voices (increment 6): busprobe.prg32; /api/runtime shows
     stolen 1, overridden 1, dropped 1; with --protocol its save too.
The board's address is not printed or kept.
"""
from __future__ import annotations

import argparse
import json
import struct
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from prg32.usb_protocol import (  # noqa: E402
    RUN, ProtocolClient, open_stream, save_delete, save_export, save_list, upload_cartridge)
from prg32.save.prg32sav import unpack  # noqa: E402

START = b"PLAY_TRACK SUCCESS"
END = b"TRACKER STOPPED: END OF TRACK"


class Console:
    """Reads a stream on a thread (or through the protocol client's reads) and
    keeps every chunk with its host time."""

    def __init__(self, stream) -> None:
        self.stream = stream
        self.chunks: list[tuple[float, bytes]] = []
        self.lock = threading.Lock()

    @property
    def in_waiting(self):
        return getattr(self.stream, "in_waiting", None)

    def write(self, data: bytes) -> int:
        return self.stream.write(data)

    def read(self, size: int) -> bytes:
        data = self.stream.read(size)
        if data:
            with self.lock:
                self.chunks.append((time.monotonic(), data))
        return data

    def close(self) -> None:
        self.stream.close()

    def text(self) -> bytes:
        with self.lock:
            return b"".join(chunk for _, chunk in self.chunks)

    def marker(self, marker: bytes, after: float):
        with self.lock:
            chunks = list(self.chunks)
        data = bytearray()
        times: list[float] = []
        for stamp, chunk in chunks:
            data.extend(chunk)
            times.extend([stamp] * len(chunk))
        start = 0
        while True:
            index = data.find(marker, start)
            if index < 0:
                return None
            stamp = times[index + len(marker) - 1]
            if stamp >= after:
                return stamp
            start = index + 1


def runtime(url: str) -> dict:
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        return json.loads(reply.read().decode())


def http_upload_run(url: str, cartridge: Path, slot: str) -> str:
    result = subprocess.run(
        [sys.executable, "-m", "prg32", "esp32c6", "upload", str(cartridge), "--url", url,
         "--slot", slot, "--command", "run"], capture_output=True, text=True, cwd=ROOT)
    run = subprocess.run(
        [sys.executable, "-m", "prg32", "esp32c6", "run", "--url", url, "--slot", slot],
        capture_output=True, text=True, cwd=ROOT)
    return f"upload exit {result.returncode}, run exit {run.returncode}"


def http_run(url: str, slot: str) -> str:
    run = subprocess.run(
        [sys.executable, "-m", "prg32", "esp32c6", "run", "--url", url, "--slot", slot],
        capture_output=True, text=True, cwd=ROOT)
    return f"run exit {run.returncode}"


def pump(console: Console, seconds: float) -> None:
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        console.read(4096)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--console", required=True)
    parser.add_argument("--http", required=True)
    parser.add_argument("--protocol", action="store_true")
    parser.add_argument("--slot", default="cart7")
    parser.add_argument("--cartridges", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    carts = Path(args.cartridges)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    report: list[str] = []

    def say(line: str) -> None:
        print(line, flush=True)
        report.append(line)

    console = Console(open_stream(args.console, 115200, 0.2))
    client = ProtocolClient(console, timeout=10.0) if args.protocol else None

    def start(cartridge: str, upload: bool) -> str:
        if client is not None:
            if upload:
                reply = upload_cartridge(client, cartridge, (carts / cartridge).read_bytes(),
                                         args.slot, command="run")
                return f"running={reply.get('running')}"
            return f"running={client.request_json(RUN, {'slot': args.slot}).get('running')}"
        return http_upload_run(args.http, carts / cartridge, args.slot) if upload \
            else http_run(args.http, args.slot)

    # 1 + 2: tempo probe, three runs; runtime counters during the first.
    for run in range(3):
        began = time.monotonic()
        say(f"tempo run {run + 1}: {start('tempo_probe.prg32', run == 0)}")
        if run == 0:
            pump(console, 3.0)
            first, t_first = runtime(args.http), time.monotonic()
            pump(console, 10.0)
            second, t_second = runtime(args.http), time.monotonic()
            a, b = first["audio"], second["audio"]
            rate = (b["engine_frames"] - a["engine_frames"]) / (t_second - t_first)
            say(f"runtime: engine_rate {b['engine_rate']} output_rate {b['output_rate']} "
                f"running {b['running']}; {rate:.0f} engine frames per host second over "
                f"{t_second - t_first:.2f} s; output buffers +{b['output_buffers'] - a['output_buffers']}; "
                f"underruns +{b['underruns'] - a['underruns']} (total {b['underruns']})")
        deadline = time.monotonic() + 45.0
        while time.monotonic() < deadline:
            console.read(4096)
            s = console.marker(START, began)
            if s is not None and console.marker(END, s) is not None:
                break
        s = console.marker(START, began)
        e = console.marker(END, s) if s is not None else None
        if s is None or e is None:
            say(f"tempo run {run + 1}: markers not seen (start {s is not None}, end {e is not None})")
        else:
            say(f"tempo run {run + 1}: {e - s:.3f} s for 20.000 s; tempo {20.0 / (e - s) * 100:.2f}%")
    final = runtime(args.http)["audio"]
    say(f"after the tempo runs: underruns total {final['underruns']}")

    # 3: 16-bit samples.
    say(f"pcm16_probe: {start('pcm16_probe.prg32', True)}")
    pump(console, 3.0)
    audio = runtime(args.http)["audio"]
    cart = runtime(args.http)["cart"]
    say(f"pcm16_probe runtime: cart {cart['name']} loaded {cart['loaded']} audio {cart['audio']}; "
        f"dropped {audio['notes_dropped']}")
    if client is not None:
        data = unpack(save_export(client, "name:pcm16-probe", 0)).payload
        magic, ch8, ch16, free, dropped = struct.unpack("<IiiII", data)
        say(f"pcm16_probe save: magic {magic:08x} channel8 {ch8} channel16 {ch16} free {free} "
            f"dropped {dropped}")
        say(f"pcm16_probe save deleted: {save_delete(client, 'name:pcm16-probe', 0)}")

    # 4: buses and lost voices.
    say(f"busprobe: {start('busprobe.prg32', True)}")
    pump(console, 3.0)
    audio = runtime(args.http)["audio"]
    say(f"busprobe runtime: stolen {audio['voices_stolen']} overridden "
        f"{audio['voices_overridden']} dropped {audio['notes_dropped']}")
    if client is not None:
        data = unpack(save_export(client, "name:busprobe", 0)).payload
        v = struct.unpack("<II9iIIIII", data)
        say(f"busprobe save: free at start {v[1]} channels {list(v[2:11])} free when full {v[11]} "
            f"stolen {v[12]} overridden {v[13]} dropped {v[14]} loss_count(7) {v[15]}")
        say(f"busprobe save deleted: {save_delete(client, 'name:busprobe', 0)}")

    pump(console, 1.0)
    (out / "console.log").write_bytes(console.text())
    (out / "report.txt").write_text("\n".join(report) + "\n", encoding="utf-8")
    console.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
