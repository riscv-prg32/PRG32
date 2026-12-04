"""Boot a PRG32 QEMU (ESP32-C3) image, wait, dump the virtual panel's VRAM
through the monitor, and write it as PNG. Phase C increment 1 evidence.

usage: qemu_panel_capture.py <build_dir> <panel_w> <panel_h> <out_prefix> [seconds]
"""
import socket
import struct
import subprocess
import sys
import time
import zlib

build, width, height, prefix = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
seconds = float(sys.argv[5]) if len(sys.argv) > 5 else 25.0
monitor_port = 5556
serial_log = prefix + "_console.txt"
vram = prefix + "_vram.rgb565"

cmd = [
    "qemu-system-riscv32", "-M", "esp32c3", "-m", "4M",
    "-drive", f"file={build}/qemu_flash.bin,if=mtd,format=raw",
    "-drive", f"file={build}/qemu_efuse.bin,if=none,format=raw,id=efuse",
    "-global", "driver=nvram.esp32c3.efuse,property=drive,value=efuse",
    "-global", "driver=timer.esp32c3.timg,property=wdt_disable,value=true",
    "-nic", "user,model=open_eth",
    "-display", "sdl",
    "-monitor", f"tcp:127.0.0.1:{monitor_port},server=on,wait=off",
    "-serial", f"file:{serial_log}",
]
qemu = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
try:
    time.sleep(seconds)
    with socket.create_connection(("127.0.0.1", monitor_port), timeout=10) as mon:
        mon.settimeout(2)
        def send(line):
            mon.sendall(line.encode() + b"\n")
            time.sleep(1.5)
            try:
                return mon.recv(65536).decode(errors="replace")
            except socket.timeout:
                return ""
        send("")
        send(f'pmemsave 0x20000000 {width * height * 2} "{vram}"')
        time.sleep(2)
        send("quit")
finally:
    try:
        qemu.wait(timeout=10)
    except subprocess.TimeoutExpired:
        qemu.kill()

data = open(vram, "rb").read()
rows = []
for y in range(height):
    row = bytearray([0])
    for x in range(width):
        v = data[2 * (y * width + x)] | (data[2 * (y * width + x) + 1] << 8)
        row += bytes([((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31])
    rows.append(bytes(row))


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)


with open(prefix + ".png", "wb") as out:
    out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
              + chunk(b"IDAT", zlib.compress(b"".join(rows))) + chunk(b"IEND", b""))
print("wrote", prefix + ".png", "and", serial_log)
