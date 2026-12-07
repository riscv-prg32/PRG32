import socket, sys, time
mode = sys.argv[1]
deadline = time.time() + 60
while time.time() < deadline:
    try:
        s = socket.create_connection(("127.0.0.1", 5555), timeout=2)
        break
    except OSError:
        time.sleep(1)
else:
    print("no socket"); sys.exit(1)
if mode == "wait":
    s.close(); print("socket up"); sys.exit(0)
s.settimeout(0.5)
data = b""
end = time.time() + float(sys.argv[2])
while time.time() < end:
    try:
        chunk = s.recv(4096)
        if chunk:
            data += chunk
    except socket.timeout:
        pass
s.close()
for line in data.decode("utf-8", "replace").splitlines():
    if "DBGCHECK" in line or "prg32_cartridge_debug" in line:
        print(repr(line))
