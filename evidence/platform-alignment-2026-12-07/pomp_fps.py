"""Upload Pompeii to SLOT, play the walking script, print fps every 2 s."""
import json, subprocess, sys, threading, time, urllib.request
U, F, SLOT = sys.argv[1:4]
PRG = "<workspace>/PRG32"
subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "upload", "--url", U, "--slot", SLOT, "--command", "run", F], cwd=PRG, capture_output=True)
subprocess.run([sys.executable, "-m", "prg32", "esp32c6", "run", "--url", U, "--slot", SLOT], cwd=PRG, capture_output=True)
play = subprocess.Popen(["bash", sys.argv[0].replace("pomp_fps.py", "pomp_play.sh"), U])
def rt():
    return json.load(urllib.request.urlopen(U + "/api/runtime", timeout=5))
prev = rt(); t0 = time.time()
while play.poll() is None:
    time.sleep(2)
    r = rt(); t = time.time()
    print(f"t={t - t0:5.1f}s fps={(r['diag']['frame_count'] - prev['diag']['frame_count']) / (t - pt if 'pt' in dir() else 2):5.1f} heap={r['heap_free']} cart={r['cart']['name']} code={r['cart']['code_size']}", flush=True)
    prev = r; pt = t
