"""The stuck QEMU store (full to the byte, every delete refused by the old
firmware) under the fixed firmware: delete every probe save."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))  # the repository root
from prg32.usb_protocol import ProtocolClient, open_stream
from prg32.save.transfer import ProtocolSaves

saves = ProtocolSaves(ProtocolClient(open_stream("socket://127.0.0.1:5555", 115200, 10.0), 30.0))
saves.require()
l = saves.list()
print(f"before: {l['count']} saves, {l['capacity'] - l['used']} bytes free, full_deletes {l['store'].get('full_deletes')}")
for s in sorted(l["saves"], key=lambda s: (s["app"], s["slot"])):
    if s["app"].startswith("org.prg32.probe"):
        print(f"delete {s['app']} slot {s['slot']}: {saves.delete(s['app'], s['slot'])}")
l = saves.list()
print(f"after: {l['count']} saves, {l['capacity'] - l['used']} bytes free, full_deletes {l['store'].get('full_deletes')}, "
      f"compactions {l['store'].get('compactions')}")
saves.close()
