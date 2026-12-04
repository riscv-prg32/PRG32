"""Time the tempo probe's 20.000 s track on a PRG32 target (Phase D evidence).

Usage (from the repository root, ESP-IDF's Python for pyserial):
  python3 measure_tempo.py <endpoint> [--upload <cartridge> | --run] [--slot cartN]
                           [--seconds S] [--log FILE]

<endpoint> is socket://127.0.0.1:5555 (QEMU) or a serial port. With --upload,
the cartridge is uploaded with command "run" over the device protocol; with
--run, the slot is run again without an upload; with neither, the script
only listens (start the probe another way, for example over HTTP). Every byte read is timestamped on the host; the script prints the
host time of the firmware's "PLAY_TRACK SUCCESS" line and of the next
"TRACKER STOPPED: END OF TRACK" line, and their difference. The track is 160
ticks at 120 BPM, 20.000 s of tracker time. Console lines reach the host a
few milliseconds after they are printed, the same delay at both ends.
"""
from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))

from prg32.usb_protocol import RUN, ProtocolClient, open_stream, upload_cartridge  # noqa: E402

START = b"PLAY_TRACK SUCCESS"
END = b"TRACKER STOPPED: END OF TRACK"


class TeeStream:
    """Passes reads through and keeps every chunk with its host time."""

    def __init__(self, stream) -> None:
        self.stream = stream
        self.chunks: list[tuple[float, bytes]] = []

    @property
    def in_waiting(self):
        return getattr(self.stream, "in_waiting", None)

    def write(self, data: bytes) -> int:
        return self.stream.write(data)

    def read(self, size: int) -> bytes:
        data = self.stream.read(size)
        if data:
            self.chunks.append((time.monotonic(), data))
        return data

    def close(self) -> None:
        self.stream.close()


def find_marker(chunks: list[tuple[float, bytes]], marker: bytes, after: float = 0.0):
    """Host time of the chunk that completes the first `marker` after `after`."""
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


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("endpoint")
    parser.add_argument("--upload")
    parser.add_argument("--run", action="store_true",
                        help="run --slot over the device protocol without uploading")
    parser.add_argument("--slot", default="0")
    parser.add_argument("--seconds", type=float, default=40.0,
                        help="how long to listen after the start")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--log", help="write the whole console read to this file")
    args = parser.parse_args()

    tee = TeeStream(open_stream(args.endpoint, args.baud, 0.2))
    client = ProtocolClient(tee, timeout=10.0)
    began = time.monotonic()
    if args.upload:
        data = Path(args.upload).read_bytes()
        reply = upload_cartridge(client, "tempo-probe", data, args.slot, command="run")
        print(f"upload: {reply}")
    elif args.run:
        print(f"run: {client.request_json(RUN, {'slot': args.slot})}")
    deadline = time.monotonic() + args.seconds
    while time.monotonic() < deadline:
        tee.read(4096 if tee.in_waiting is None else max(1, tee.in_waiting or 1))
        start = find_marker(tee.chunks, START, began)
        if start is not None and find_marker(tee.chunks, END, start) is not None:
            break
    client.close()
    if args.log:
        Path(args.log).write_bytes(b"".join(chunk for _, chunk in tee.chunks))

    start = find_marker(tee.chunks, START, began)
    end = find_marker(tee.chunks, END, start) if start is not None else None
    if start is None or end is None:
        print(f"markers not seen: start={start is not None} end={end is not None}")
        tail = b"".join(chunk for _, chunk in tee.chunks)[-600:]
        print(tail.decode("latin-1", "replace"))
        return 1
    seconds = end - start
    print(f"track: {seconds:.3f} s for 20.000 s of tracker time; tempo {20.0 / seconds * 100:.2f}%")
    return 0


if __name__ == "__main__":
    sys.exit(main())
