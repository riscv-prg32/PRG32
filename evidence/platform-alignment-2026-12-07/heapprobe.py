"""Free heap per cartridge on a board, sampled while it plays and after the next one starts.
Usage: heapprobe.py URL ARCHDIR SLOT id [id ...]"""
import json, os, subprocess, sys, time, urllib.request
U, ARCH, SLOT = sys.argv[1:4]
PRG = "<workspace>/PRG32"
def rt():
    for _ in range(10):
        try: return json.load(urllib.request.urlopen(U + "/api/runtime", timeout=5))
        except Exception: time.sleep(2)
r = rt(); print("boot", r["heap_free"], r["uptime_ms"], r["reset_reason"], flush=True)
for gid in sys.argv[4:]:
    f = os.path.join(os.path.abspath(ARCH), gid + ".prg32")
    subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", "--url", U, "--slot", SLOT, "--command", "run", f], cwd=PRG, capture_output=True, timeout=180)
    subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", U, "--slot", SLOT], cwd=PRG, capture_output=True, timeout=60)
    samples = []
    for t in (3, 8, 15, 25):
        time.sleep(t - (samples[-1][0] if samples else 0))
        r = rt(); samples.append((t, r["heap_free"]))
    print(gid, r["cart"]["name"], "heap", [s[1] for s in samples], "min", r["heap_min"], "uptime", r["uptime_ms"], r["reset_reason"], flush=True)
