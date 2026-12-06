"""Save payload fields, the host side of components/prg32/include/prg32_save_data.h.

A cartridge that writes its save with the C helpers stores each field one
after the other, little-endian, with no padding. `SaveWriter` builds the same
bytes on a host (to prepare a save for `save-import`), and `SaveReader` reads
them back (from a `.prg32sav` payload, see prg32sav.unpack). Both follow the C
rules: a put that does not fit, or a get past the end, marks the object failed,
and later puts and gets do nothing (gets return 0).

    reader = SaveReader(unpack(container).payload)
    level, best, sound = reader.u32(), reader.i32(), reader.u8()
    if not reader.ok: ...
"""

from __future__ import annotations

import struct

from prg32.save.prg32sav import MAX_SIZE


class SaveWriter:
    def __init__(self, capacity: int = MAX_SIZE) -> None:
        self.capacity = capacity
        self.data = bytearray()
        self.failed = False

    def _put(self, raw: bytes) -> None:
        if self.failed or len(raw) > self.capacity - len(self.data):
            self.failed = True
            return
        self.data += raw

    def u8(self, value: int) -> None:
        self._put(struct.pack("<B", value & 0xFF))

    def u16(self, value: int) -> None:
        self._put(struct.pack("<H", value & 0xFFFF))

    def u32(self, value: int) -> None:
        self._put(struct.pack("<I", value & 0xFFFFFFFF))

    def i16(self, value: int) -> None:
        self.u16(value)

    def i32(self, value: int) -> None:
        self.u32(value)

    def bytes(self, raw: bytes) -> None:
        self._put(bytes(raw))

    @property
    def ok(self) -> bool:
        return not self.failed

    def payload(self) -> bytes:
        """The bytes to save; refuses a failed writer, as the C commit does."""
        if self.failed:
            raise ValueError("a field did not fit: the save would be cut short")
        return bytes(self.data)


class SaveReader:
    def __init__(self, payload: bytes) -> None:
        self.data = bytes(payload)
        self.offset = 0
        self.failed = False

    def _get(self, count: int) -> bytes | None:
        if self.failed or count > len(self.data) - self.offset:
            self.failed = True
            return None
        raw = self.data[self.offset:self.offset + count]
        self.offset += count
        return raw

    def _unpack(self, fmt: str) -> int:
        raw = self._get(struct.calcsize(fmt))
        return 0 if raw is None else struct.unpack(fmt, raw)[0]

    def u8(self) -> int:
        return self._unpack("<B")

    def u16(self) -> int:
        return self._unpack("<H")

    def u32(self) -> int:
        return self._unpack("<I")

    def i16(self) -> int:
        return self._unpack("<h")

    def i32(self) -> int:
        return self._unpack("<i")

    def bytes(self, count: int) -> bytes:
        raw = self._get(count)
        return b"" if raw is None else raw

    @property
    def ok(self) -> bool:
        return not self.failed

    @property
    def left(self) -> int:
        return 0 if self.failed else len(self.data) - self.offset
