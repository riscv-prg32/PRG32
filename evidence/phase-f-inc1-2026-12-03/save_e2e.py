"""Run the save_data demo on QEMU twice, across a QEMU restart, pressing A
twice in the first run; save a screendump of each run (source-built QEMU only
for the C6 machine; the C3 machine of ESP-IDF QEMU supports screendump too)."""
import json, socket, subprocess, sys, time
from pathlib import Path
import prg32.qemu.smoke_test as st
from prg32.usb_protocol import key_sequence

chip, cart, out_dir = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
st.select_chip(chip)
cmd = [st.qemu_binary(), *st.qemu_machine_args(st.TARGET["chip"], st.TARGET["image"], st.TARGET["efuse"]),
       "-nic", "user,model=open_eth", "-display", "sdl", "-monitor", "tcp:127.0.0.1:5556,server=on,wait=off",
       "-serial", "tcp:127.0.0.1:5555,server=on,wait=off,nodelay=on"]

def screendump(path):
    m = socket.create_connection(("127.0.0.1", 5556), timeout=5)
    time.sleep(0.5); m.recv(4096)
    m.sendall(f"screendump {path}\n".encode()); time.sleep(1.5); m.close()

for run in (1, 2):
    log = open(out_dir / f"qemu_{chip}_run{run}.log", "wb")
    proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
    client = None
    try:
        client, info = st.wait_for_hello(proc)
        print(f"run {run}: boot", info.get("target"), json.dumps(info.get("runtime")))
        reply = st.upload_cartridge(client, cart, cart.read_bytes(), "cart1", "run")
        print(f"run {run}: running", reply.get("running"), reply.get("name"))
        time.sleep(2.0)
        if run == 1:
            key_sequence(client, [["A"], ["A"]])
            time.sleep(1.0)
        screendump(out_dir / f"qemu_{chip}_save_run{run}.ppm")
    finally:
        if client:
            client.close()
        st.stop_qemu(proc)
        log.close()
