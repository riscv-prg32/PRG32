"""Whole-Store check over a board's HTTP API (C6 or P4).

For each cartridge: upload with run into SLOT, wait, measure frames per second
over 5 s, press all 11 keys, check the main loop kept running (frame count went
up, uptime did not restart), the screen changed, and the free heap.
Usage: storecheck.py URL ARCHDIR SLOT OUT.json
"""
import hashlib, json, subprocess, sys, time, urllib.request, glob, os
U, ARCH, SLOT, OUT = sys.argv[1:5]
KEYS = ["UP","DOWN","LEFT","RIGHT","START","A","B","C","D","L","R"]
PRG = "<workspace>/PRG32"

def rt():
    for _ in range(10):
        try:
            return json.load(urllib.request.urlopen(U + "/api/runtime", timeout=5))
        except Exception:
            time.sleep(2)
    return None

def shot():
    try:
        return hashlib.sha1(urllib.request.urlopen(U + "/api/screenshot.bmp", timeout=15).read()).hexdigest()[:10]
    except Exception:
        return None

def key(k, hold=150):
    req = urllib.request.Request(U + "/api/key", data=json.dumps({"action": "press", "keys": [k], "hold_ms": hold}).encode(), method="POST")
    try:
        urllib.request.urlopen(req, timeout=5).read(); return True
    except Exception:
        return False

results = []
for f in sorted(glob.glob(os.path.abspath(ARCH) + "/*.prg32")):
    gid = os.path.basename(f)[:-6]
    r0 = rt()
    up = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", "--url", U, "--slot", SLOT, "--command", "run", f],
                        cwd=PRG, capture_output=True, text=True, timeout=180)
    ok_upload = up.returncode == 0
    # The HTTP upload only stores; select the slot to run it.
    sel = subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", U, "--slot", SLOT],
                         cwd=PRG, capture_output=True, text=True, timeout=60)
    ok_upload = ok_upload and sel.returncode == 0
    time.sleep(6)
    a = rt(); t0 = time.time()
    time.sleep(5)
    b = rt(); t1 = time.time()
    fps = None
    if a and b:
        fps = round((b["diag"]["frame_count"] - a["diag"]["frame_count"]) / (t1 - t0), 1)
    s0 = shot()
    keys_ok = sum(key(k) for k in KEYS for _ in [time.sleep(0.4)])
    time.sleep(2)
    c = rt(); s1 = shot()
    restarted = bool(c and b and c["uptime_ms"] < b["uptime_ms"]) or bool(a and r0 and a["uptime_ms"] < r0["uptime_ms"])
    advancing = bool(c and b and c["diag"]["frame_count"] > b["diag"]["frame_count"])
    row = dict(id=gid, upload=ok_upload, upload_msg=(up.stdout + up.stderr + sel.stdout + sel.stderr).strip().splitlines()[-2:] , fps=fps,
               keys=keys_ok, advancing=advancing, restarted=restarted, screen_changed=(s0 != s1),
               heap=c and c["heap_free"], heap_min=c and c["heap_min"], underruns=c and c["audio"]["underruns"],
               reset_reason=c and c.get("reset_reason"), cart=c and c.get("cart", {}).get("name"), cart_code=c and c.get("cart", {}).get("code_size"))
    print(json.dumps(row), flush=True)
    results.append(row)
json.dump(results, open(OUT, "w"), indent=1)
