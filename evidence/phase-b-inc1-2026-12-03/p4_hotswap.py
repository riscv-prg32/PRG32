"""Phase B checks on a running board, over one open port (modem lines left as
the OS set them):
 1. repeated hot replacement: alternate cartridges with `run`, each running
    a few seconds; any panic, reboot, or error in the console fails it;
 2. invalid cartridges: corrupt payload CRC, truncated image, bad magic, an
    empty image; each must be refused and
    the board must keep answering HELLO.

Run from the repository root after sourcing ESP-IDF:
  python3 p4_hotswap.py PORT ROUNDS CARTRIDGE.prg32 ..."""
import sys, time, json, struct, zlib
from prg32.usb_protocol import open_stream, ProtocolClient, upload_cartridge, hello

port = sys.argv[1]
rounds = int(sys.argv[2])
carts = sys.argv[3:]
BAD = ("Guru Meditation", "panic", "abort()", "rst:0x", "ESP-ROM:", "Backtrace", "illegal instruction", "Load access fault", "Instruction access fault")

s = open_stream(port, 115200, 15)
c = ProtocolClient(s, 15)
log = bytearray()

def drain(seconds):
    end = time.time() + seconds
    while time.time() < end:
        log.extend(s.read(4096))

def bad_seen(text):
    return [b for b in BAD if b in text]

results = {"hello": hello(c), "swaps": [], "invalid": []}
slots = ["cart1", "cart2"]
for r in range(rounds):
    for i, path in enumerate(carts):
        data = open(path, "rb").read()
        mark = len(log)
        t0 = time.time()
        try:
            reply = upload_cartridge(c, path, data, slots[i % 2], "run")
        except SystemExit as exc:
            reply = {"ok": False, "error": str(exc)}
        dt = time.time() - t0
        drain(3.0)
        text = log[mark:].decode("utf-8", "replace")
        results["swaps"].append({"round": r, "cart": path.split("/")[-1], "slot": slots[i % 2],
                                 "ok": reply.get("ok"), "running": reply.get("running"),
                                 "upload_s": round(dt, 2), "bad": bad_seen(text)})
        print(results["swaps"][-1], flush=True)

good = open(carts[0], "rb").read()
hdr_size = struct.unpack_from("<H", good, 8)[0] if len(good) > 10 else 0

def corrupt_crc(d):
    d = bytearray(d); d[-1 if len(d) < 200 else 150] ^= 0xFF; return bytes(d)

cases = {
    "payload_byte_flipped": corrupt_crc(good),
    "truncated_to_40_bytes": good[:40],
    "bad_magic": b"XXXX" + good[4:],
    "empty_image": b"",
}
for name, data in cases.items():
    mark = len(log)
    try:
        reply = upload_cartridge(c, f"{name}.prg32", data, "cart3", "run")
    except SystemExit as exc:
        reply = {"ok": False, "error": str(exc)}
    except Exception as exc:  # noqa: BLE001
        reply = {"ok": False, "error": f"{type(exc).__name__}: {exc}"}
    drain(1.5)
    alive = hello(c).get("ok")
    text = log[mark:].decode("utf-8", "replace")
    results["invalid"].append({"case": name, "reply": reply, "hello_after": alive, "bad": bad_seen(text)})
    print(results["invalid"][-1], flush=True)

s.close()
open(sys.argv[0] + ".console.txt", "wb").write(bytes(log))
print("SUMMARY", json.dumps({
    "swaps": len(results["swaps"]),
    "swap_failures": [x for x in results["swaps"] if not x["ok"] or x["bad"]],
    "invalid_accepted": [x for x in results["invalid"] if x["reply"].get("ok")],
    "invalid_board_dead": [x for x in results["invalid"] if not x["hello_after"] or x["bad"]],
}))
