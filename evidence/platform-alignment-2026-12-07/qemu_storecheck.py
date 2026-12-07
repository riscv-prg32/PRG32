"""Whole-Store check on QEMU over the device protocol, with monitor screendumps.

For each qemu cartridge: upload with run into cart1, wait, press the 11 keys one
by one and require each to be released again (the main loop read it), compare
the screen before and after, check HELLO's uptime never went back (no restart).
"""
import glob, hashlib, json, os, socket, subprocess, sys, time
sys.path.insert(0, "<workspace>/PRG32")
from prg32.qemu import smoke_test as s
from prg32.usb_protocol import ProtocolClient, open_stream, hello, upload_cartridge, key_press

ARCH, OUT = sys.argv[1], sys.argv[2]
SHOT = "<scratch>/store/qshot.ppm"
KEYS = ["UP", "DOWN", "LEFT", "RIGHT", "START", "A", "B", "C", "D", "L", "R"]
cmd = [s.qemu_binary(), *s.qemu_machine_args(s.TARGET["chip"], s.TARGET["image"], s.TARGET["efuse"]),
       "-nic", "user,model=open_eth", "-display", "sdl", "-monitor", "tcp:127.0.0.1:4444,server=on,wait=off",
       "-serial", "tcp:127.0.0.1:5555,server=on,wait=off,nodelay=on"]
qemu = subprocess.Popen(cmd, stdout=open("<scratch>/store/qemu-stderr.log", "w"), stderr=subprocess.STDOUT, cwd="<workspace>/PRG32")

def monitor(command):
    with socket.create_connection(("127.0.0.1", 4444), timeout=5) as m:
        m.recv(4096); m.sendall((command + "\n").encode()); time.sleep(0.8); m.recv(65536)

def shot():
    try:
        os.path.exists(SHOT) and os.remove(SHOT)
        monitor("screendump " + SHOT)
        return hashlib.sha1(open(SHOT, "rb").read()).hexdigest()[:10]
    except Exception as e:
        return None

client = None
deadline = time.time() + 90
while time.time() < deadline:
    try:
        client = ProtocolClient(open_stream("socket://127.0.0.1:5555", 115200, 2.0), timeout=10.0)
        hello(client); break
    except (OSError, SystemExit):
        client = None; time.sleep(1)
if client is None:
    print("no HELLO", qemu.poll()); qemu.terminate(); sys.exit(1)

results = []
for f in sorted(glob.glob(os.path.abspath(ARCH) + "/*.prg32")):
    gid = os.path.basename(f)[:-6]
    before = hello(client)["runtime"]["uptime_ms"]
    try:
        upload_cartridge(client, f, open(f, "rb").read(), "cart1", command="run", chunk_size=1024)
        upload = "ok"
    except BaseException as e:
        upload = "refused: " + str(e)[:120]
    time.sleep(5)
    s0 = shot()
    released = 0
    for k in KEYS:
        try:
            key_press(client, [k], 50)
            time.sleep(0.6)
            r = key_press(client, ["LEFT" if k != "LEFT" else "RIGHT"], 1)
            released += k not in r.get("active", [])
        except BaseException:
            pass
        time.sleep(0.3)
    time.sleep(1.5)
    s1 = shot()
    rt = hello(client)["runtime"]
    row = dict(id=gid, upload=upload, keys_read=released, restarted=rt["uptime_ms"] < before,
               screen_changed=s0 != s1, heap=rt["heap_free"])
    print(json.dumps(row), flush=True)
    results.append(row)
json.dump(results, open(OUT, "w"), indent=1)
qemu.terminate(); qemu.wait()
