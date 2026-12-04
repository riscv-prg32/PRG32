"""Phase D increment 10 on a board or QEMU: long_aud_probe and long_mod_probe.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 long_board_probe.py --dir <folder with the two .prg32> --slot <slot>
                              (--protocol <serial port or socket URL> | --http http://<board>)

Each probe is uploaded to the slot and run, one after the other. With
--protocol its record is read from save slot 0, which is then deleted; with
--http (an ESP32-C6 whose native USB port is not available) it is read from
the blocks the probe draws, in /api/screenshot.bmp: the screen offset is the
one at which the record's check word (the XOR of the other five) holds. The
expected values come from the engine rules (docs/software/audio_engine.md#long-samples):
  AUD0, 70000 frames at the base pitch: stops on frame 70000, 3174.6 engine ms
  MOD, 70000 bytes at B-3 (step 93291): stops on frame 49175, 2230.2 engine ms
the probe sees each stop at its next frame, so the measured time lies between
the whole millisecond and that plus the longest gap between two of its frames,
which the probe records (max_gap_ms). The board's address is
not printed.
"""
from __future__ import annotations

import argparse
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

PROBES = [("long-aud-probe", "long_aud_probe.prg32", 0x41474E4C, 3174),
          ("long-mod-probe", "long_mod_probe.prg32", 0x4D474E4C, 2230)]
FIELDS = ("magic", "start", "voices", "played_ms", "position", "max_gap_ms", "check")
WORDS = len(FIELDS)


def valid(words: tuple[int, ...]) -> bool:
    check = 0
    for w in words[:WORDS - 1]:
        check ^= w
    return check == words[WORDS - 1] and words[0] in (p[2] for p in PROBES)


def from_screenshot(bmp: bytes) -> tuple[int, ...] | None:
    width, height = struct.unpack_from("<ii", bmp, 18)
    offset = struct.unpack_from("<I", bmp, 10)[0]
    row_size = (width * 3 + 3) & ~3

    def lit(x: int, y: int) -> bool:
        if not (0 <= x < width and 0 <= y < height):
            return False
        at = offset + (height - 1 - y) * row_size + x * 3
        return sum(bmp[at:at + 3]) > 3 * 128

    for oy in range(0, height - 100):
        for ox in range(0, width - 300):
            words = []
            for row in range(WORDS):
                w = 0
                for bit in range(32):
                    w = (w << 1) | lit(ox + 8 + bit * 9 + 4, oy + 40 + row * 12 + 4)
                words.append(w)
            if valid(tuple(words)):
                return tuple(words)
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dir", required=True)
    parser.add_argument("--slot", required=True)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--protocol")
    group.add_argument("--http")
    args = parser.parse_args()
    client = None
    if args.protocol:
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
    failures = 0
    for name, file, magic, want_ms in PROBES:
        data = (Path(args.dir) / file).read_bytes()
        if client is not None:
            reply = upload_cartridge(client, name, data, args.slot, command="run")
            print(f"{name}: upload+run over the protocol, running={reply.get('running')}")
            time.sleep(8.0)
            words = struct.unpack(f"<{WORDS}I", unpack(save_export(client, f"name:{name}", 0)).payload[:4 * WORDS])
            print(f"{name}: save deleted {save_delete(client, f'name:{name}', 0)}")
        else:
            for command in (["upload", str(Path(args.dir) / file), "--url", args.http,
                             "--slot", args.slot, "--command", "run"],
                            ["run", "--url", args.http, "--slot", args.slot]):
                done = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", *command],
                                      capture_output=True, text=True, cwd=ROOT)
                print(f"{name}: {command[0]} over HTTP, exit {done.returncode}")
            time.sleep(8.0)
            with urllib.request.urlopen(args.http + "/api/screenshot.bmp", timeout=30) as reply:
                found = from_screenshot(reply.read())
            if found is None:
                print(f"{name}: no valid record on the screen")
                failures += 1
                continue
            words = found
        record = dict(zip(FIELDS, words))
        ok = valid(words) and record["magic"] == magic
        played = record["played_ms"]
        slack = record["max_gap_ms"]
        ok = ok and want_ms <= played <= want_ms + 1 + slack
        if magic == PROBES[1][2]:
            ok = ok and record["start"] == 0 and record["voices"] == 1
        position = record["position"]
        where = f"order {position >> 8} row {position & 0xff}" if position != 0xFFFFFFFF else "stopped"
        print(f"{name}: start {struct.unpack('<i', struct.pack('<I', record['start']))[0]}, "
              f"voices {record['voices']}, played {played if played != 0xFFFFFFFF else 'never stopped'} "
              f"engine ms (expected {want_ms} to {want_ms + 1 + slack}: the longest frame gap {slack} ms)"
              + (f", MOD at {where}" if magic == PROBES[1][2] else "")
              + f": {'PASS' if ok else 'FAIL'}")
        failures += not ok
    if args.http:
        with urllib.request.urlopen(args.http + "/api/runtime", timeout=5) as reply:
            import json
            audio = json.loads(reply.read().decode())["audio"]
        print(f"runtime: underruns {audio.get('underruns')}, voices {audio.get('voices')}")
    if client is not None:
        client.stream.close()
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
