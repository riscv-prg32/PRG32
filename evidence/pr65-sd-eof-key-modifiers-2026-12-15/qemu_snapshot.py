import socket, struct, sys, time, zlib
out = sys.argv[1]; W, H = 320, 240
raw = out + ".rgb565"
with socket.create_connection(("127.0.0.1", 5556), timeout=10) as m:
    m.settimeout(2)
    def send(l):
        m.sendall(l.encode() + b"\n"); time.sleep(1.0)
        try: m.recv(65536)
        except socket.timeout: pass
    send(""); send(f'pmemsave 0x20000000 {W*H*2} "{raw}"'); time.sleep(1)
d = open(raw, "rb").read(); rows = []
for y in range(H):
    r = bytearray([0])
    for x in range(W):
        v = d[2*(y*W+x)] | (d[2*(y*W+x)+1] << 8)
        r += bytes([((v>>11)&31)*255//31, ((v>>5)&63)*255//63, (v&31)*255//31])
    rows.append(bytes(r))
c = lambda k, b: struct.pack(">I", len(b)) + k + b + struct.pack(">I", zlib.crc32(k+b) & 0xFFFFFFFF)
open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(b"".join(rows))) + c(b"IEND", b""))
print("wrote", out)
