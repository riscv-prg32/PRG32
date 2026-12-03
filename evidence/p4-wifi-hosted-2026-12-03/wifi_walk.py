"""Walk SETUP > WIFI SETUP on an ESP32-P4 with ESP-Hosted, with KEY messages.

Usage: python wifi_walk.py PORT OUTDIR
Writes no cartridge slot and saves no Wi-Fi setting: ACCESS POINT is left at
its first text field with B. The console is the record (no screenshots on
the P4). Network names are not printed by this script.
"""
import sys, time
from prg32.usb_protocol import open_stream, ProtocolClient, hello, key_press

port, outdir = sys.argv[1], sys.argv[2]

class Tee:
    def __init__(self, inner):
        self.inner, self.log = inner, bytearray()
    def read(self, n):
        data = self.inner.read(n); self.log.extend(data); return data
    def write(self, data):
        return self.inner.write(data)
    @property
    def in_waiting(self):
        return getattr(self.inner, "in_waiting", 0)
    def close(self):
        self.inner.close()

s = Tee(open_stream(port, 115200, 15))
c = ProtocolClient(s, 15)
marks = []
def drain(seconds):
    end = time.time() + seconds
    while time.time() < end:
        s.read(4096)
def mark(name, wait=1.2):
    drain(wait); marks.append((name, len(s.log)))
def keys(*names, wait=0.9):
    for n in names:
        key_press(c, [n], 150); time.sleep(0.45)
    time.sleep(wait)

for _ in range(30):
    try:
        info = hello(c); break
    except SystemExit:
        time.sleep(2)
print("hello", info.get("target"), info.get("firmware"), flush=True)
mark("00_start")
keys("DOWN", "DOWN", "A");          mark("01_settings")
keys("A", wait=1.5);                mark("02_wifi_mode_chooser")
keys("A", wait=1.0);                mark("03_scan_and_list", wait=6.0)
keys(*["DOWN"] * 10);               mark("04_list_back_selected")
keys("A", wait=1.0);                mark("05_mode_chooser_after_list_back", wait=3.0)
keys("DOWN", "DOWN");               mark("06_mode_back_selected")
keys("A");                          mark("07_settings_after_wifi_back")
keys("A", wait=1.5);                mark("08_wifi_mode_chooser_again")
keys("UP", "A");                    mark("09_ap_ssid_text_input")
keys("B");                          mark("10_mode_chooser_after_cancel")
keys("B");                          mark("11_settings_after_B")
for _ in range(6):
    keys("DOWN", wait=0.1)
keys("A");                          mark("12_main_after_settings_back")
print("hello after walk", hello(c).get("ok"), flush=True)
drain(1.0); s.close()
open(f"{outdir}/p4_wifi_console.txt", "wb").write(bytes(s.log))
prev = 0
for name, end in marks:
    seg = bytes(s.log[prev:end]).decode("utf-8", "replace"); prev = end
    scans = [l.split("prg32_wifi: ")[1] for l in seg.splitlines() if "Wi-Fi scan found" in l]
    print(f"{name:36s} main_menu_frames={seg.count('setup_menu => prg32_gfx_present'):3d} "
          f"scans={scans} panic={'Guru' in seg or 'assert failed' in seg or 'abort()' in seg}", flush=True)
