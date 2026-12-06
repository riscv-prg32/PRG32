"""QEMU probe of the save write interval (Phase F increment 12), save_data in cart1."""
import struct, subprocess, sys, time
from prg32.usb_protocol import ProtocolClient, open_stream
from prg32.save.transfer import ProtocolSaves
from prg32.save.prg32sav import unpack

PORT = "socket://127.0.0.1:5555"

def saves():
    s = ProtocolSaves(ProtocolClient(open_stream(PORT, 115200, 5), 5))
    s.require()
    return s

def state(label):
    s = saves()
    try:
        listing = s.list("name:SaveDataC")
        store = s.list().get("store", {})
        coins = None
        if any(x["slot"] == 1 for x in listing.get("saves", [])):
            coins = struct.unpack("<I", unpack(s.export("name:SaveDataC", 1)).payload)[0]
    finally:
        s.close()
    print(f"{label}: coins {coins}, appends {store.get('appends')}, skipped {store.get('skipped')}, busy {store.get('busy')}", flush=True)

def cli(*args):
    r = subprocess.run([sys.executable, "-m", "prg32", *args], capture_output=True, text=True)
    print("$ prg32 " + " ".join(args) + f" -> {r.returncode}: " + (r.stdout + r.stderr).strip().splitlines()[-1], flush=True)

for _ in range(60):
    try:
        saves().close(); break
    except BaseException:
        time.sleep(2)
cli("esp32c6", "run", "--port", PORT, "--slot", "cart1")
time.sleep(3)
state("after the start (slot 0 written by the cartridge)")
cli("qemu", "key", "A", "--hold-ms", "100")
time.sleep(0.5)
state("A once")
time.sleep(1.5)
cli("qemu", "key", "A", "A", "--hold-ms", "100", "--gap-ms", "200")
time.sleep(0.5)
state("A twice, 300 ms apart, 2 s after the first")
time.sleep(1.5)
cli("qemu", "key", "A", "--hold-ms", "100")
time.sleep(0.5)
state("A once more, 1.8 s later")
