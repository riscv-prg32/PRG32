"""Save transfers over the device protocol (save ABI 1.9, Phase F increment 2).

The host client in prg32/usb_protocol.py runs against an in-memory model of
the firmware's SAVE_LIST, SAVE_EXPORT, SAVE_IMPORT, and SAVE_DELETE handlers
(components/prg32/prg32_usb_protocol.c); the store behind them is traced on
the real firmware sources by tests/golden/harness_save.c (save_transfer.txt).
Message numbers, the capability, and the limits are read from the firmware
sources, so the two sides cannot drift apart. Wire format:
docs/software/usb_protocol.md, "Save messages".
"""

from __future__ import annotations

import hashlib
import json
import re
import struct
import unittest
from pathlib import Path

from prg32.esp32c6.saves_esp32c6 import save_file_name
from prg32.save.prg32sav import HEADER_SIZE, SaveContainer, pack, unpack
from prg32.usb_protocol import (
    FLAG_FINAL,
    FLAG_RESEND,
    HELLO,
    MAX_CHUNK,
    SAVE_DATA,
    SAVE_DATA_PREFIX,
    SAVE_DELETE,
    SAVE_EXPORT,
    SAVE_IMPORT,
    SAVE_LIST,
    STATUS,
    Frame,
    FrameDecoder,
    ProtocolClient,
    encode_frame,
    require_saves,
    save_delete,
    save_export,
    save_import,
    save_list,
)

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "components" / "prg32" / "prg32_usb_protocol.c"
VECTORS = ROOT / "tests" / "golden" / "vectors.json"
EXPORT_CHUNK = 960   # PROTOCOL_SAVE_CHUNK in the firmware


def pattern(size: int, seed: int) -> bytes:
    """harness_save.c pattern()."""
    return bytes((seed * 31 + i * 7 + (i >> 8)) & 0xFF for i in range(size))


class FakeSaveDevice:
    """The firmware's save handlers, over a dictionary of containers."""

    def __init__(self, capabilities=("upload", "keys", "saves"), page_size: int = 2) -> None:
        self.decoder = FrameDecoder()
        self.pending = bytearray()
        self.capabilities = list(capabilities)
        self.page_size = page_size
        self.saves: dict[tuple[str, int], bytes] = {}
        self.sequence = 1
        self.import_buffer: bytearray | None = None
        self.import_total = 0
        self.import_done: dict | None = None
        self.last_chunk: bytes = b""
        self.drop_reply_of_import_chunk: int | None = None
        self.import_chunks = 0
        self.stores = 0
        self.change_during_export = 0   # rewrite the save after this many pieces
        self.export_pieces = 0
        self.import_flags: list[int] = []

    # -- model of prg32_save_host.h --
    def store(self, container: bytes) -> dict:
        save = unpack(container)
        stored = SaveContainer(save.app_id, save.slot, save.schema, save.payload,
                               self.sequence, save.timestamp)
        self.sequence += 1
        self.stores += 1
        self.saves[(save.app_id, save.slot)] = pack(stored)
        return self.entry(stored)

    @staticmethod
    def entry(save: SaveContainer) -> dict:
        return {"app": save.app_id, "slot": save.slot, "size": len(save.payload),
                "schema": save.schema, "sequence": save.sequence, "timestamp": save.timestamp}

    # -- transport --
    def _reply(self, request: Frame, kind: int, payload: bytes, flags: int = FLAG_FINAL) -> None:
        self.pending.extend(encode_frame(Frame(kind, request.request_id, payload, flags)))

    def _status(self, request: Frame, value: dict) -> None:
        self._reply(request, STATUS, json.dumps(value).encode())

    def write(self, data: bytes) -> int:
        for frame in self.decoder.feed(data):
            handler = {
                HELLO: self._hello, SAVE_LIST: self._list, SAVE_EXPORT: self._export,
                SAVE_IMPORT: self._import, SAVE_DELETE: self._delete,
            }[frame.message_type]
            handler(frame)
        return len(data)

    def read(self, size: int) -> bytes:
        data = bytes(self.pending[:size])
        del self.pending[:size]
        return data

    def close(self) -> None:
        pass

    def _hello(self, frame: Frame) -> None:
        self._status(frame, {"ok": True, "capabilities": self.capabilities})

    def _list(self, frame: Frame) -> None:
        request = json.loads(frame.payload or b"{}")
        start = request.get("start", 0)
        entries = [self.entry(unpack(blob)) for blob in self.saves.values()]
        page = []
        index = start
        while index < len(entries) and len(page) < self.page_size:
            if not request.get("app") or entries[index]["app"] == request["app"]:
                page.append(entries[index])
            index += 1
        reply = {"ok": True, "saves": page, "count": len(entries), "capacity": 262112,
                 "used": sum(len(b) + 3 & ~3 for b in self.saves.values()),
                 "slots": 9, "max_size": 16384, "app_quota": 65536}
        if index < len(entries):
            reply["next"] = index
        self._status(frame, reply)

    def _export(self, frame: Frame) -> None:
        request = json.loads(frame.payload)
        key = (request["app"], request["slot"])
        if key not in self.saves:
            self._status(frame, {"ok": False, "error": "save not found"})
            return
        if self.change_during_export and self.export_pieces == self.change_during_export:
            old = unpack(self.saves[key])
            self.store(pack(SaveContainer(old.app_id, old.slot, old.schema, old.payload[::-1])))
        self.export_pieces += 1
        blob = self.saves[key]
        sequence = unpack(blob).sequence
        if "sequence" in request and request["sequence"] != sequence:
            self._status(frame, {"ok": False, "error": "save changed during export"})
            return
        offset = request.get("offset", 0)
        piece = blob[offset:offset + EXPORT_CHUNK]
        final = FLAG_FINAL if offset + len(piece) == len(blob) else 0
        self._reply(frame, SAVE_DATA, SAVE_DATA_PREFIX.pack(offset, len(blob), sequence) + piece, final)

    def _import(self, frame: Frame) -> None:
        self.import_chunks += 1
        self.import_flags.append(frame.flags)
        offset = struct.unpack_from("<I", frame.payload)[0]
        data = frame.payload[4:]
        received = len(self.import_buffer) if self.import_buffer is not None else self.import_total
        if frame.flags & FLAG_RESEND and data == self.last_chunk and offset + len(data) == received:
            reply = {"ok": True, "received": received, "total": self.import_total}
            if self.import_done:
                reply["stored"] = self.import_done
            self._status(frame, reply)
            return
        if offset == 0:
            self.import_buffer = bytearray()
            self.import_total = HEADER_SIZE + struct.unpack_from("<I", data, 12)[0]
            self.import_done = None
        if self.import_buffer is None or offset != len(self.import_buffer):
            self.import_buffer = None
            self._status(frame, {"ok": False, "error": "out-of-order save chunk"})
            return
        self.import_buffer.extend(data)
        self.last_chunk = data
        reply = {"ok": True, "received": len(self.import_buffer), "total": self.import_total}
        if len(self.import_buffer) == self.import_total:
            self.import_done = self.store(bytes(self.import_buffer))
            self.import_buffer = None
            reply["stored"] = self.import_done
        if self.drop_reply_of_import_chunk == self.import_chunks:
            return
        self._status(frame, reply)

    def _delete(self, frame: Frame) -> None:
        request = json.loads(frame.payload)
        existed = self.saves.pop((request["app"], request["slot"]), None) is not None
        self._status(frame, {"ok": True, "deleted": existed})


def client_for(device: FakeSaveDevice) -> ProtocolClient:
    return ProtocolClient(device, timeout=0.3)


class SaveClientTests(unittest.TestCase):
    def test_import_list_export_delete(self) -> None:
        device = FakeSaveDevice()
        client = client_for(device)
        saves = [
            pack(SaveContainer("org.example.alpha", 2, 7, pattern(2000, 61), 77, 1764720000)),
            pack(SaveContainer("org.example.alpha", 8, 1, pattern(16384, 2))),
            pack(SaveContainer("name:Pong", 0, 1, b"")),
        ]
        stored = [save_import(client, blob) for blob in saves]
        self.assertEqual([s["sequence"] for s in stored], [1, 2, 3])
        self.assertEqual(stored[0]["timestamp"], 1764720000)

        listing = save_list(client)
        self.assertEqual(len(listing["saves"]), 3)   # two pages of two
        self.assertNotIn("next", listing)
        self.assertEqual(len(save_list(client, "org.example.alpha")["saves"]), 2)

        exported = save_export(client, "org.example.alpha", 8)
        self.assertEqual(len(exported), HEADER_SIZE + 16384)   # 18 pieces of at most 960
        save = unpack(exported)
        self.assertEqual(save.payload, pattern(16384, 2))
        self.assertEqual(save.sequence, 2)
        self.assertEqual(len(save_export(client, "name:Pong", 0)), HEADER_SIZE)

        self.assertTrue(save_delete(client, "name:Pong", 0))
        self.assertFalse(save_delete(client, "name:Pong", 0))
        with self.assertRaisesRegex(SystemExit, "save not found"):
            save_export(client, "name:Pong", 0)

    def test_large_import_is_chunked(self) -> None:
        device = FakeSaveDevice()
        blob = pack(SaveContainer("org.example.alpha", 1, 1, pattern(16384, 9)))
        save_import(client_for(device), blob)
        self.assertEqual(device.import_chunks, -(-len(blob) // MAX_CHUNK))   # 5 chunks
        self.assertEqual(unpack(device.saves[("org.example.alpha", 1)]).payload, pattern(16384, 9))

    def test_lost_import_reply_is_resent_once_and_not_stored_twice(self) -> None:
        for lost in (1, 5):   # a middle chunk and the last one
            device = FakeSaveDevice()
            device.drop_reply_of_import_chunk = lost
            stored = save_import(client_for(device), pack(SaveContainer("a.b", 1, 1, pattern(16384, 3))))
            self.assertEqual(device.stores, 1)
            self.assertEqual(stored["sequence"], 1)
            self.assertEqual(device.import_flags.count(FLAG_RESEND), 1)

    def test_same_file_twice_is_stored_twice(self) -> None:
        # Without the resend flag, offset 0 always starts a new import.
        device = FakeSaveDevice()
        blob = pack(SaveContainer("a.b", 1, 1, b"x"))
        client = client_for(device)
        save_import(client, blob)
        self.assertEqual(save_import(client, blob)["sequence"], 2)
        self.assertEqual(device.stores, 2)

    def test_export_restarts_once_when_the_save_changes(self) -> None:
        device = FakeSaveDevice()
        client = client_for(device)
        save_import(client, pack(SaveContainer("a.b", 1, 1, pattern(3000, 1))))
        device.change_during_export = 1
        exported = unpack(save_export(client, "a.b", 1))
        self.assertEqual(exported.payload, pattern(3000, 1)[::-1])   # the new save, whole
        self.assertEqual(exported.sequence, 2)

    def test_invalid_save_is_refused_before_sending(self) -> None:
        device = FakeSaveDevice()
        blob = bytearray(pack(SaveContainer("a.b", 1, 1, b"data")))
        blob[-1] ^= 1
        with self.assertRaisesRegex(SystemExit, "CRC mismatch"):
            save_import(client_for(device), bytes(blob))
        self.assertEqual(device.import_chunks, 0)

    def test_old_firmware_without_saves_is_refused(self) -> None:
        device = FakeSaveDevice(capabilities=("upload", "run", "keys"))
        with self.assertRaisesRegex(SystemExit, "does not transfer saves"):
            require_saves(client_for(device))

    def test_file_names(self) -> None:
        self.assertEqual(save_file_name("name:Pong", 3), "name_Pong.slot3.prg32sav")
        self.assertEqual(save_file_name("org.example.game", 0), "org.example.game.slot0.prg32sav")
        self.assertEqual(save_file_name("../x y", 1), "_x_y.slot1.prg32sav")


class FirmwareAgreementTests(unittest.TestCase):
    """The SDK constants match prg32_usb_protocol.c."""

    def setUp(self) -> None:
        self.source = FIRMWARE.read_text(encoding="utf-8")

    def firmware_value(self, name: str) -> int:
        match = re.search(rf"\b{name}\s*=\s*(0x[0-9A-Fa-f]+)", self.source) or \
            re.search(rf"#define {name} (0x[0-9A-Fa-f]+|\d+)u", self.source)
        self.assertIsNotNone(match, name)
        return int(match.group(1), 0)

    def test_message_numbers(self) -> None:
        for name, value in (("SAVE_LIST", SAVE_LIST), ("SAVE_EXPORT", SAVE_EXPORT),
                            ("SAVE_IMPORT", SAVE_IMPORT), ("SAVE_DELETE", SAVE_DELETE),
                            ("SAVE_DATA", SAVE_DATA)):
            self.assertEqual(self.firmware_value(f"MESSAGE_{name}"), value, name)
        self.assertEqual(self.firmware_value("PROTOCOL_FLAG_RESEND"), FLAG_RESEND)

    def test_capability_and_export_piece(self) -> None:
        self.assertIn('\\"saves\\"', self.source)
        self.assertEqual(self.firmware_value("PROTOCOL_SAVE_CHUNK"), EXPORT_CHUNK)
        # One SAVE_DATA frame: header, prefix, piece within the 1,024-byte ring.
        self.assertLessEqual(24 + SAVE_DATA_PREFIX.size + EXPORT_CHUNK,
                             self.firmware_value("PROTOCOL_TX_RING_BYTES"))

    def test_exported_vector_reads_as_sent(self) -> None:
        """save_export.bin is what harness_save.c exported after importing
        a save made elsewhere (sequence 77 there): the console's sequence,
        everything else as sent."""
        recorded = json.loads(VECTORS.read_text(encoding="utf-8"))["vectors"]["save_export.bin"]
        expected = pack(SaveContainer("org.example.alpha", 2, 7, pattern(2000, 61), 1, 1764720000))
        self.assertEqual(hashlib.sha256(expected).hexdigest(), recorded["sha256"])
        self.assertEqual(len(expected), recorded["bytes"])


if __name__ == "__main__":
    unittest.main()
