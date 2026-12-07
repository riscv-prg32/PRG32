"""Five-target multiplayer check: the Poing Wall in one room on QEMU, the ESP32-C6,
the ESP32-P4, two PRG32-Qt consoles and PRG32-iOS, against the local server.
Records the server's connection count and device list every 5 s, the Qt and iOS
results, and each board's runtime afterwards."""
import json, os, socket, subprocess, sys, threading, time, urllib.request
sys.path.insert(0, "<workspace>/PRG32")
from prg32.qemu import smoke_test as s
from prg32.usb_protocol import ProtocolClient, open_stream, hello, upload_cartridge

S = "<scratch>"
PRG = "<workspace>/PRG32"
SERVER = "http://127.0.0.1:8081"
WS = sys.argv[1]
C6, P4 = sys.argv[2], sys.argv[3]
SECONDS = int(sys.argv[4]) if len(sys.argv) > 4 else 60
TOKEN = open(S + "/mp-admin-token").read().strip()
WALL_C6 = PRG + "/cartridges/poingwall/dist/poingwall-esp32c6.prg32"
WALL_Q = PRG + "/cartridges/poingwall/dist/poingwall-qemu.prg32"
out = {"samples": []}

def admin(path):
    req = urllib.request.Request(SERVER + path, headers={"Authorization": "Bearer " + TOKEN})
    return json.load(urllib.request.urlopen(req, timeout=5))

def rt(url):
    return json.load(urllib.request.urlopen(url + "/api/runtime", timeout=5))

# QEMU
qemu = subprocess.Popen([s.qemu_binary(), *s.qemu_machine_args(s.TARGET["chip"], s.TARGET["image"], s.TARGET["efuse"]),
                         "-nic", "user,model=open_eth", "-display", "sdl", "-monitor", "none",
                         "-serial", "tcp:127.0.0.1:5555,server=on,wait=off,nodelay=on"],
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
client = None
for _ in range(90):
    try:
        client = ProtocolClient(open_stream("socket://127.0.0.1:5555", 115200, 2.0), timeout=10.0); hello(client); break
    except (OSError, SystemExit):
        client = None; time.sleep(1)
upload_cartridge(client, WALL_Q, open(WALL_Q, "rb").read(), "cart1", command="run", chunk_size=1024)
out["qemu"] = "running"
# Boards over HTTP: store into cart5, then select it.
for name, url in (("c6", C6), ("p4", P4)):
    for args in (["upload", "--url", url, "--slot", "cart5", WALL_C6], ["run", "--url", url, "--slot", "cart5"]):
        r = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", *args], cwd=PRG, capture_output=True, text=True)
        out[name + "_" + args[0]] = (r.returncode, (r.stdout + r.stderr).strip().splitlines()[-1:])
time.sleep(8)
# Qt (two consoles) and iOS in the same room, for the same time.
qt = subprocess.Popen([S + "/qt-app/prg32qt_multiplayer_check", WALL_Q, WS, "2", str(SECONDS)],
                      stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
env = dict(os.environ, PRG32_MP_SERVER=WS, PRG32_MP_CARTRIDGE=WALL_Q, PRG32_MP_SECONDS=str(SECONDS),
           PRG32_MP_EXPECT_PEERS="5")
ios = subprocess.Popen(["swift", "test", "--filter", "testCartridgeSharesRoomWithOtherHosts"],
                       cwd="<workspace>/PRG32-iOS", env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
end = time.time() + SECONDS + 60
while time.time() < end and (qt.poll() is None or ios.poll() is None):
    try:
        st = json.load(urllib.request.urlopen(SERVER + "/api/stats", timeout=5))
        dev = admin("/api/admin/devices")
        out["samples"].append({"t": round(time.time()), "stats": st, "devices": dev})
    except Exception as e:
        out["samples"].append({"error": str(e)})
    time.sleep(5)
out["qt"] = (qt.wait(), qt.stdout.read()[-3000:])
ios_out = ios.stdout.read()
out["ios"] = (ios.wait(), [l for l in ios_out.splitlines() if "CROSSHOST" in l or "error" in l or "passed" in l or "failed" in l][-8:])
for name, url in (("c6", C6), ("p4", P4)):
    try:
        r = rt(url); out[name + "_runtime"] = {k: r[k] for k in ("uptime_ms", "heap_free", "heap_min", "reset_reason")}
        out[name + "_runtime"]["cart"] = r["cart"].get("name"); out[name + "_runtime"]["underruns"] = r["audio"]["underruns"]
    except Exception as e:
        out[name + "_runtime"] = str(e)
out["qemu_alive"] = bool(hello(client))
qemu.terminate(); qemu.wait()
json.dump(out, open(S + "/store/mp-five.json", "w"), indent=1)
print(json.dumps({k: v for k, v in out.items() if k != "samples"}, indent=1)[:6000])
