"""Walk the setup menus with KEY messages and record each screen.

Usage: python3 menu_walk.py PORT OUTDIR CART [MONITOR_HOST:PORT]
With a QEMU monitor address, each step saves OUTDIR/<step>.png (screendump);
without one (a board), the steps only run and the console is read separately.
The cartridge is stored with command "store", which returns to setup.
"""
import socket, sys, time
from prg32.usb_protocol import open_stream, ProtocolClient, hello, upload_cartridge, key_press

port, outdir, cart = sys.argv[1], sys.argv[2], sys.argv[3]
monitor = sys.argv[4] if len(sys.argv) > 4 else None

def drain(seconds):
    end = time.time() + seconds
    while time.time() < end:
        s.read(max(1, s.in_waiting or 1)) if hasattr(s.inner, "in_waiting") else s.read(4096)

last_end = [0]
def shot(name):
    # steps: (name, since the previous screen, idle start, idle end). The idle
    # part has no key pressed, so it shows only what this screen prints.
    idle_start = len(s.log)
    drain(1.2)
    steps.append((name, last_end[0], idle_start, len(s.log)))
    last_end[0] = len(s.log)
    if not monitor:
        return
    host, mport = monitor.split(":")
    with socket.create_connection((host, int(mport)), 5) as m:
        m.recv(4096)
        m.sendall(f'screendump {outdir}/{name}.png -f png\n'.encode())
        time.sleep(0.8)
        m.recv(4096)

class Tee:
    """Keep every byte read, so the console text between frames is kept."""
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
steps = []  # (name, start offset in s.log)
for _ in range(30):
    try:
        info = hello(c); break
    except SystemExit:
        time.sleep(2)
print("hello", info.get("target"), info.get("firmware"), flush=True)
data = open(cart, "rb").read()
for slot in ("cart1", "cart2"):
    r = upload_cartridge(c, cart, data, slot, "store")
    print("store", slot, r.get("ok"), flush=True)
time.sleep(2.5)

def keys(*names, wait=0.9):
    for n in names:
        key_press(c, [n], 150)
        time.sleep(0.45)
    time.sleep(wait)

# Main setup menu: RUN CARTRIDGE, DEFAULT CARTRIDGE, SETUP, BROWSE STORE, ABOUT, EXIT
shot("01_main")
keys("A");                          shot("02_run_cartridge_list")           # picker with BACK row
keys(*["DOWN"] * 9);                shot("03_run_cartridge_back_selected")
keys("A");                          shot("04_back_to_main")
keys("DOWN", "A");                  shot("05_default_cartridge")            # NO DEFAULT + BACK
keys(*["DOWN"] * 10);               shot("06_default_back_selected")
keys("A");                          shot("07_back_to_main")
keys("DOWN", "A");                  shot("08_settings")                     # settings with BACK
keys("A", wait=1.5);                shot("09_wifi_setup")                   # Wi-Fi screen
keys("A");                          shot("10_settings_after_wifi_back")
keys("A", wait=1.5);                shot("10b_wifi_setup_again")            # proves BACK returned to settings
keys("A");                          shot("10c_settings_again")
for _ in range(6):
    keys("DOWN", wait=0.1)
time.sleep(0.8);                    shot("11_settings_back_selected")
keys("A");                          shot("12_main_after_settings_back")
keys("DOWN", "DOWN", "A");          shot("13_about")
keys("A");                          shot("14_main_after_about")
keys("UP", "UP", "UP", "UP", "A");  shot("15_run_cartridge_again")
keys("START");                      shot("16_cartridge_menu")               # context menu with BACK
keys("DOWN", "DOWN", "DOWN");       shot("17_cartridge_menu_back_selected")
keys("A");                          shot("18_picker_after_context_back")
keys("B");                          shot("19_main_after_B")
print("hello after walk", hello(c).get("ok"), flush=True)
drain(1.0)
s.close()
open(f"{outdir}/console.txt", "wb").write(bytes(s.log))
# Console of each step: the step's screen is on from its mark to the next one.
for name, since, idle0, idle1 in steps:
    idle = bytes(s.log[idle0:idle1]).decode("utf-8", "replace")
    entry = bytes(s.log[since:idle1]).decode("utf-8", "replace")
    print(f"{name:34s} main_menu_frames_while_idle={idle.count('setup_menu => prg32_gfx_present'):3d} "
          f"wifi_unavailable_on_entry={entry.count('Wi-Fi setup: not available')}", flush=True)
