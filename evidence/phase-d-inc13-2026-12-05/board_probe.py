"""Phase D increment 13 on a board or QEMU: mix_probe.prg32 through the firmware.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_probe.py --cartridge mix_probe.prg32 --slot <slot>
                         [--protocol <serial port or socket URL>] [--http http://<board>]
  python3 board_probe.py --decode <saves partition dump>

Uploads and runs the probe over the device protocol with --protocol (the
ESP32-P4, QEMU), or starts it from a slot already written with --http alone
(an ESP32-C6 whose native USB port is not available: write the slot with
esptool first). With --http, /api/runtime is read every 0.5 s for 20 s: the
mix_mode the probe switches every 4 s, the scheduled-call counters, and the
engine frames and underruns over the run. With --protocol the probe's save
slot 0 is exported, decoded and deleted. --decode finds the probe's record
(magic 'MIX3') in a dump of the saves partition. The board's address is not
printed.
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

FIELDS = ("magic voices mode_bad mode_per_bus mode_shared queued refused queue_full "
          "queued_after_stop late tempo_queued note_off_ms frames_waited effect_voice").split()
LAYOUT = "<II iii I i I I I i I I i"
NOTE_OFF_MS = 622  # golden harness: notes at +1 ... +560, NOTE_OFF one 62 ms tick later


def decode(payload: bytes) -> str:
    values = dict(zip(FIELDS, struct.unpack(LAYOUT, payload[:struct.calcsize(LAYOUT)])))
    values["magic"] = f"{values['magic']:08x}"
    text = " ".join(f"{k} {v}" for k, v in values.items())
    frame = values["note_off_ms"] / max(1, values["frames_waited"])
    return (f"{text}\nnote_off_ms - {NOTE_OFF_MS} = {values['note_off_ms'] - NOTE_OFF_MS} ms "
            f"(the cartridge sees it at its next frame, {frame:.1f} ms on average, and reads the "
            f"clock a buffer at a time; 1000 without the scheduled tempo)")


def runtime(url: str) -> dict:
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        return json.loads(reply.read().decode())


def watch(url: str, seconds: float) -> None:
    first = runtime(url)
    start = time.monotonic()
    modes = []
    while time.monotonic() - start < seconds:
        body = runtime(url)
        mode = body["audio"].get("mix_mode")
        if mode is None:
            print("runtime has no mix_mode: firmware older than increment 13")
            return
        if not modes or modes[-1][1] != mode:
            modes.append((time.monotonic() - start, mode))
        time.sleep(0.5)
    last = runtime(url)
    elapsed = time.monotonic() - start
    a, b = first["audio"], last["audio"]
    print("mix_mode changes (host s, mode): " +
          ", ".join(f"{t:.1f} {m}" for t, m in modes))
    print(f"runtime: cart {last['cart']['name']} loaded {last['cart']['loaded']}; "
          f"scheduled_late {b['scheduled_late']} scheduled_refused {b['scheduled_refused']} "
          f"voices_stolen {b['voices_stolen']} voices_overridden {b['voices_overridden']} "
          f"notes_dropped {b['notes_dropped']}")
    print(f"{elapsed:.2f} s: {(b['engine_frames'] - a['engine_frames']) / elapsed:.0f} engine "
          f"frames per host second; output buffers +{b['output_buffers'] - a['output_buffers']}; "
          f"underruns +{b['underruns'] - a['underruns']} (total {b['underruns']}); render_max_us "
          f"{b.get('render_max_us')}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cartridge")
    parser.add_argument("--slot")
    parser.add_argument("--protocol")
    parser.add_argument("--http")
    parser.add_argument("--seconds", type=float, default=20.0)
    parser.add_argument("--decode")
    args = parser.parse_args()
    if args.decode:
        dump = Path(args.decode).read_bytes()
        at = dump.find(struct.pack("<I", 0x3358494D))
        if at < 0:
            print("no MIX3 record in the dump")
            return 1
        print(decode(dump[at:]))
        return 0
    client = None
    if args.protocol:
        from prg32.usb_protocol import (  # noqa: E402
            ProtocolClient, open_stream, upload_cartridge)
        data = Path(args.cartridge).read_bytes()
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
        reply = upload_cartridge(client, "mix-probe", data, args.slot, command="run")
        print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    else:
        before = runtime(args.http)
        print(f"firmware ABI hash 0x{before.get('cart_abi_hash', 0):08x}; features "
              f"{before.get('cart_abi_features')}; mix_mode {before['audio'].get('mix_mode')}")
        run = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", args.http,
                              "--slot", args.slot], capture_output=True, text=True, cwd=ROOT)
        print(f"run over HTTP: exit {run.returncode}")
    if args.http:
        time.sleep(2.0)
        watch(args.http, args.seconds)
    else:
        time.sleep(3.0)
    if client is not None:
        from prg32.save.prg32sav import unpack  # noqa: E402
        from prg32.usb_protocol import save_delete, save_export  # noqa: E402
        payload = unpack(save_export(client, "name:mix-probe", 0)).payload
        print("save: " + decode(payload))
        print(f"save deleted: {save_delete(client, 'name:mix-probe', 0)}")
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
