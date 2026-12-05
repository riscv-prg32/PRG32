"""Phase D increment 14 on a board or QEMU: handle_probe.prg32 through the firmware.

Usage (repository root, ESP-IDF's Python for pyserial):
  python3 board_probe.py --cartridge handle_probe.prg32 --slot <slot>
                         [--protocol <serial port or socket URL>] [--http http://<board>]
  python3 board_probe.py --decode <saves partition dump>

Uploads and runs the probe over the device protocol with --protocol (the
ESP32-P4, QEMU), or starts it from a slot already written with --http alone
(an ESP32-C6 whose native USB port is not available: write the slot with
esptool first). With --http, /api/runtime is read every 0.5 s for 20 s:
stale_handles, which the probe's listening loop raises by 1 every 6 s, and the
engine frames and underruns over the run. With --protocol the probe's save
slot 0 is exported, decoded and deleted. --decode finds the probe's record
(magic 'HND4') in a dump of the saves partition. The board's address is not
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

FIELDS = ("magic voices handle_positive playing_after_start set_results stop_result "
          "playing_after_stop stale_results stale_count release_count release_unused "
          "release_past refused reuse_same_voice reuse_stop reuse_kept note_handle_ok "
          "note_end_ms unregistered").split()
LAYOUT = "<II iiiii i I iiii iii i I i"
EXPECTED = {"magic": "34444e48", "handle_positive": 1, "playing_after_start": 1,
            "set_results": 0, "stop_result": 0, "playing_after_stop": 0,
            "stale_results": -5, "stale_count": 5, "release_count": 2, "release_unused": 0,
            "release_past": -1, "refused": -2, "reuse_same_voice": 1, "reuse_stop": -1,
            "reuse_kept": 1, "note_handle_ok": 1, "unregistered": -1}
NOTE_MS = 200  # note_handle(..., 200 ms)


def decode(payload: bytes) -> str:
    values = dict(zip(FIELDS, struct.unpack(LAYOUT, payload[:struct.calcsize(LAYOUT)])))
    values["magic"] = f"{values['magic']:08x}"
    text = " ".join(f"{k} {v}" for k, v in values.items())
    wrong = [k for k, v in EXPECTED.items() if values[k] != v]
    return (f"{text}\nexpected values: {'all as expected' if not wrong else 'DIFFER: ' + ', '.join(wrong)}"
            f"; note_end_ms - {NOTE_MS} = {values['note_end_ms'] - NOTE_MS} ms (the cartridge sees "
            f"the end at its next frame and reads the clock a buffer at a time)")


def runtime(url: str) -> dict:
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        return json.loads(reply.read().decode())


def watch(url: str, seconds: float) -> None:
    first = runtime(url)
    start = time.monotonic()
    changes = []
    while time.monotonic() - start < seconds:
        body = runtime(url)
        stale = body["audio"].get("stale_handles")
        if stale is None:
            print("runtime has no stale_handles: firmware older than increment 14")
            return
        if not changes or changes[-1][1] != stale:
            changes.append((time.monotonic() - start, stale))
        time.sleep(0.5)
    last = runtime(url)
    elapsed = time.monotonic() - start
    a, b = first["audio"], last["audio"]
    print("stale_handles changes (host s, count): " +
          ", ".join(f"{t:.1f} {m}" for t, m in changes))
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
        at = dump.find(struct.pack("<I", 0x34444E48))
        if at < 0:
            print("no HND4 record in the dump")
            return 1
        print(decode(dump[at:]))
        return 0
    client = None
    if args.protocol:
        from prg32.usb_protocol import (  # noqa: E402
            ProtocolClient, open_stream, upload_cartridge)
        data = Path(args.cartridge).read_bytes()
        client = ProtocolClient(open_stream(args.protocol, 115200, 0.2), timeout=10.0)
        reply = upload_cartridge(client, "handle-probe", data, args.slot, command="run")
        print(f"upload+run over the protocol: running={reply.get('running')} slot={reply.get('slot')}")
    else:
        before = runtime(args.http)
        print(f"firmware ABI hash 0x{before.get('cart_abi_hash', 0):08x}; features "
              f"{before.get('cart_abi_features')}; stale_handles "
              f"{before['audio'].get('stale_handles')}")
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
        payload = unpack(save_export(client, "name:handle-probe", 0)).payload
        print("save: " + decode(payload))
        print(f"save deleted: {save_delete(client, 'name:handle-probe', 0)}")
        client.stream.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
