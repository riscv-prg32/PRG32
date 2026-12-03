"""Save transfers over the device protocol on a QEMU machine (Phase F inc. 2).

    PRG32_QEMU=<patched qemu> python3 save_transfer_e2e.py <chip> <save_data_c.prg32> <out_dir>

Runs on a copy of the build's qemu_flash.bin in <out_dir>, with its saves
partition erased, so the build is left as it was. First QEMU run: the save_data demo makes its saves (A pressed
twice: STARTS 1, COINS 2); the host lists, exports, deletes, and imports them
(a changed coin count, and a 16 KiB save of another application in five
chunks), and checks every refusal. Second run, after a QEMU restart: the
demo reads the imported coins. Every check prints PASS or FAIL; the exit code
is the number of failures."""
import json, socket, struct, subprocess, shutil, sys, time
from pathlib import Path

import prg32.qemu.smoke_test as st
from prg32.save.prg32sav import SaveContainer, pack, unpack
from prg32.usb_protocol import (FLAG_RESEND, SAVE_DATA, SAVE_EXPORT, SAVE_IMPORT, STATUS,
                                hello, key_sequence, save_delete, save_export, save_import,
                                save_list)

chip, cart, out_dir = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
out_dir.mkdir(parents=True, exist_ok=True)
st.select_chip(chip)
flash = out_dir / f"qemu_flash_{chip}.bin"
shutil.copyfile(st.TARGET["image"], flash)
# Start from an erased "saves" partition (0x330000, 512 KiB in
# profiles/partitions_prg32.csv), whatever earlier runs left in the image.
with open(flash, "r+b") as image:
    image.seek(0x330000)
    image.write(b"\xff" * (512 * 1024))
cmd = [st.qemu_binary(), *st.qemu_machine_args(st.TARGET["chip"], str(flash), st.TARGET["efuse"]),
       "-nic", "user,model=open_eth", "-display", "sdl",
       "-monitor", "tcp:127.0.0.1:5556,server=on,wait=off",
       "-serial", "tcp:127.0.0.1:5555,server=on,wait=off,nodelay=on"]
APP = "name:SaveDataC"
failures = 0


def check(name, ok, detail=""):
    global failures
    failures += 0 if ok else 1
    print(f"{'PASS' if ok else 'FAIL'} {name}" + (f": {detail}" if detail else ""), flush=True)


def screendump(path):
    m = socket.create_connection(("127.0.0.1", 5556), timeout=5)
    time.sleep(0.5); m.recv(4096)
    m.sendall(f"screendump {path}\n".encode()); time.sleep(1.5); m.close()


def raw_status(client, kind, payload, flags=0):
    frame = client.request(kind, payload, timeout=30.0, flags=flags)
    return frame, (json.loads(frame.payload) if frame.message_type == STATUS else None)


def u32(save):
    return struct.unpack("<I", save.payload)[0]


for run in (1, 2):
    log = open(out_dir / f"qemu_{chip}_run{run}.log", "wb")
    proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
    client = None
    try:
        client, info = st.wait_for_hello(proc)
        print(f"run {run}: {info.get('target')} firmware {info.get('firmware')} "
              f"heap_free {info['runtime'].get('heap_free')}", flush=True)
        check(f"run {run}: HELLO lists the saves capability", "saves" in info.get("capabilities", []))
        if run == 1:
            listing = save_list(client)
            check("empty store lists no saves", listing["saves"] == [] and listing["count"] == 0,
                  json.dumps({k: listing[k] for k in ("count", "capacity", "used", "slots", "max_size", "app_quota")}))
            reply = st.upload_cartridge(client, cart, cart.read_bytes(), "cart1", "run")
            check("save_data demo running", reply.get("running") is True)
            time.sleep(2.0)
            key_sequence(client, [["A"], ["A"]])
            time.sleep(1.0)
            listing = save_list(client)
            mine = {s["slot"]: s for s in listing["saves"] if s["app"] == APP}
            check("demo made slots 0 and 1", sorted(mine) == [0, 1], json.dumps(listing["saves"]))
            boot = unpack(save_export(client, APP, 0))
            coins = unpack(save_export(client, APP, 1))
            (out_dir / f"{chip}_slot0.prg32sav").write_bytes(pack(boot))
            check("export: STARTS 1, COINS 2, schema 1",
                  u32(boot) == 1 and u32(coins) == 2 and coins.schema == 1 and coins.app_id == APP,
                  f"starts {u32(boot)} coins {u32(coins)} sequence {coins.sequence}")
            check("delete slot 1", save_delete(client, APP, 1) is True)
            check("delete slot 1 again: nothing to delete", save_delete(client, APP, 1) is False)
            stored = save_import(client, pack(SaveContainer(APP, 1, 1, struct.pack("<I", 41))))
            check("import COINS 41 into the running demo's slot 1",
                  stored["app"] == APP and stored["slot"] == 1 and stored["size"] == 4, json.dumps(stored))
            big_payload = bytes((i * 13 + 5) & 0xFF for i in range(16384))
            big = pack(SaveContainer("org.example.transfer", 8, 3, big_payload, 99, 1764720000))
            stored_big = save_import(client, big)
            back = unpack(save_export(client, "org.example.transfer", 8))
            check("16 KiB save of another application: import and export",
                  back.payload == big_payload and back.schema == 3 and back.timestamp == 1764720000
                  and back.sequence == stored_big["sequence"] and back.sequence != 99,
                  f"{len(big)} bytes, sequence {back.sequence}")
            # A resend of the final chunk after the save was stored: same answer, not stored twice.
            last = (len(big) - 1) // 4096 * 4096
            frame, status = raw_status(client, SAVE_IMPORT, struct.pack("<I", last) + big[last:], FLAG_RESEND)
            again = save_list(client, "org.example.transfer")["saves"]
            check("resent final chunk answers without storing again",
                  status and status.get("ok") and status["stored"]["sequence"] == stored_big["sequence"]
                  and len(again) == 1 and again[0]["sequence"] == stored_big["sequence"], json.dumps(status))
            bad = bytearray(pack(SaveContainer(APP, 2, 1, b"abcd")))
            bad[-1] ^= 1
            frame, status = raw_status(client, SAVE_IMPORT, struct.pack("<I", 0) + bytes(bad))
            check("damaged save refused", status == {"ok": False, "error": "save CRC mismatch"}, json.dumps(status))
            frame, status = raw_status(client, SAVE_IMPORT, struct.pack("<I", 0) + bytes(bad[:100]))
            check("short first chunk refused", status and not status["ok"], json.dumps(status))
            bad = bytearray(pack(SaveContainer(APP, 2, 1, b"abcd")))
            bad[24] = 9
            frame, status = raw_status(client, SAVE_IMPORT, struct.pack("<I", 0) + bytes(bad))
            check("slot 9 refused", status == {"ok": False, "error": "save slot out of range"}, json.dumps(status))
            frame, status = raw_status(client, SAVE_IMPORT, struct.pack("<I", 4096) + b"x")
            check("chunk without an import refused", status == {"ok": False, "error": "no save import in progress"},
                  json.dumps(status))
            request = json.dumps({"app": APP, "slot": 1, "offset": 0, "sequence": 1}).encode()
            frame, status = raw_status(client, SAVE_EXPORT, request)
            check("export naming an old sequence refused",
                  status == {"ok": False, "error": "save changed during export"}, json.dumps(status))
            frame, status = raw_status(client, SAVE_EXPORT, json.dumps({"app": APP, "slot": 5}).encode())
            check("export of a missing save refused", status == {"ok": False, "error": "save not found"},
                  json.dumps(status))
            quota = [save_import(client, pack(SaveContainer("org.example.quota", s, 1, bytes(16384))))
                     for s in range(3)]
            try:
                save_import(client, pack(SaveContainer("org.example.quota", 3, 1, bytes(16384))))
                check("fourth 16 KiB save over the 64 KiB quota refused", False)
            except SystemExit as exc:
                check("fourth 16 KiB save over the 64 KiB quota refused", str(exc) == "save quota exceeded", str(exc))
            for s in range(3):
                save_delete(client, "org.example.quota", s)
            time.sleep(0.5)
            screendump(out_dir / f"{chip}_run1.ppm")
        else:
            listing = save_list(client)
            check("saves listed after a QEMU restart",
                  sorted((s["app"], s["slot"]) for s in listing["saves"]) ==
                  [(APP, 0), (APP, 1), ("org.example.transfer", 8)], json.dumps(listing["saves"]))
            frame, status = raw_status(client, 0x05, json.dumps({"slot": "cart1"}).encode())
            check("RUN cart1", status and status.get("ok"), json.dumps(status))
            time.sleep(2.0)
            boot = unpack(save_export(client, APP, 0))
            coins = unpack(save_export(client, APP, 1))
            check("the demo read the imported coins (STARTS 2, COINS 41 kept)",
                  u32(boot) == 2 and u32(coins) == 41, f"starts {u32(boot)} coins {u32(coins)}")
            screendump(out_dir / f"{chip}_run2.ppm")
            check("HELLO still answers", hello(client).get("ok") is True)
    finally:
        if client:
            client.close()
        st.stop_qemu(proc)
        log.close()

print(f"{failures} failures")
sys.exit(failures)
