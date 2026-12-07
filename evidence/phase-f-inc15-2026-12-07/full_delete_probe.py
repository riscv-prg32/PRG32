"""Probe: fill the QEMU save store to the byte, then delete one save."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))  # the repository root
from prg32.usb_protocol import ProtocolClient, open_stream
from prg32.save.transfer import ProtocolSaves
from prg32.save.prg32sav import SaveContainer, pack

saves = ProtocolSaves(ProtocolClient(open_stream("socket://127.0.0.1:5555", 115200, 10.0), 10.0))
saves.require()
listing = saves.list()
print("before:", {k: listing[k] for k in ("count", "capacity", "used")}, len(listing["saves"]), "saves")
written = []
n = 0
def free():
    l = saves.list(); return l["capacity"] - l["used"]
while free() >= 16496:
    app = f"org.prg32.probe{n // 3}"; slot = n % 3
    saves.import_save(pack(SaveContainer(app, slot, 1, bytes([n]) * 16384))); written.append((app, slot)); n += 1
f = free()
print("after 16 KiB fills:", n, "saves, free", f)
if f >= 112:
    app = "org.prg32.probe.last"
    saves.import_save(pack(SaveContainer(app, 0, 1, bytes(f - 112)))); written.append((app, 0))
print("free now", free())
try:
    print("delete:", saves.delete(*written[0]))
except SystemExit as e:
    print("delete refused:", e)
for app, slot in reversed(written):
    try:
        saves.delete(app, slot)
    except SystemExit as e:
        print("cleanup refused", app, slot, e)
print("final:", saves.list()["count"], "free", free())
saves.close()
