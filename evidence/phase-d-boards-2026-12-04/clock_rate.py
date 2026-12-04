"""Engine frames per second of host time on a board, from /api/runtime read
twice `seconds` apart (Phase D board check). One HTTP round trip (tens of
milliseconds) at each end bounds the error; over 60 s that is about 0.1%.

Usage: python3 clock_rate.py http://<board> [seconds]
"""
import json
import sys
import time
import urllib.request


def sample(url):
    sent = time.monotonic()
    with urllib.request.urlopen(url + "/api/runtime", timeout=5) as reply:
        audio = json.loads(reply.read().decode())["audio"]
    done = time.monotonic()
    return audio, (sent + done) / 2, done - sent


url = sys.argv[1]
seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 60.0
a, ta, ra = sample(url)
time.sleep(seconds)
b, tb, rb = sample(url)
elapsed = tb - ta
rate = (b["engine_frames"] - a["engine_frames"]) / elapsed
bound = (ra + rb) / 2 / elapsed * 100
print(f"{rate:.1f} engine frames per host second over {elapsed:.2f} s "
      f"({rate / b['engine_rate'] * 100:.3f}% of {b['engine_rate']}, round trips "
      f"{ra * 1000:.0f} and {rb * 1000:.0f} ms, about +-{bound:.2f}%); output_rate {b['output_rate']}; "
      f"output buffers +{b['output_buffers'] - a['output_buffers']}; underruns "
      f"+{b['underruns'] - a['underruns']} (total {b['underruns']})")
