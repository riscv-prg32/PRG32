"""QEMU probe of the save data helpers (Phase F increment 13): the save_data demo,
rebuilt on prg32_save_data.h, reads the saves its older build wrote and writes
the same 4-byte little-endian layout. save_data in cart1."""
import subprocess, sys, time
from prg32.usb_protocol import ProtocolClient, open_stream
from prg32.save.transfer import ProtocolSaves
from prg32.save.prg32sav import unpack
from prg32.save.fields import SaveReader

PORT = "socket://127.0.0.1:5555"
APP = "name:SaveDataC"

def saves():
    s = ProtocolSaves(ProtocolClient(open_stream(PORT, 115200, 5), 5))
    s.require()
    return s

def state(label):
    s = saves()
    out = {}
    try:
        for row in s.list(APP).get("saves", []):
            c = unpack(s.export(APP, row["slot"]))
            r = SaveReader(c.payload)
            out[row["slot"]] = (r.u32(), len(c.payload), c.schema, c.payload.hex(), r.ok and r.left == 0)
    finally:
        s.close()
    print(f"{label}: " + ", ".join(f"slot {k}: value {v[0]} ({v[1]} bytes {v[3]}, schema {v[2]}, read whole {v[4]})"
                                   for k, v in sorted(out.items())), flush=True)
    return out

def cli(*args):
    r = subprocess.run([sys.executable, "-m", "prg32", *args], capture_output=True, text=True)
    print("$ prg32 " + " ".join(args) + f" -> {r.returncode}: " + (r.stdout + r.stderr).strip().splitlines()[-1], flush=True)

for _ in range(60):
    try:
        saves().close(); break
    except BaseException:
        time.sleep(2)
before = state("before, written by the increment 12 build")
cli("esp32c6", "run", "--port", PORT, "--slot", "cart1")
time.sleep(3)
after = state("after the start")
cli("qemu", "key", "A", "--hold-ms", "100")
time.sleep(1.0)
coin = state("A once")
ok = (after[0][0] == before.get(0, (0,))[0] + 1 and coin.get(1, (None,))[0] == before.get(1, (0,))[0] + 1
      and all(v[1] == 4 and v[4] for v in coin.values()))
print("PASS" if ok else "FAIL", flush=True)
