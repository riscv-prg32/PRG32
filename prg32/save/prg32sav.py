"""Read and write `.prg32sav` save containers, and name a cartridge's application.

The container and the identity rule are specified in docs/software/save_abi.md;
the firmware side is components/prg32/prg32_save.c and prg32_cart.c. The same
bytes are stored on the console's flash and exported to hosts, so a container
written here can be imported unchanged.

    from prg32.save.prg32sav import SaveContainer, pack, unpack
    blob = pack(SaveContainer("org.example.game", slot=1, schema=2, payload=b"..."))
    save = unpack(blob)
"""

from __future__ import annotations

from dataclasses import dataclass
import struct
import zlib

from prg32.store.cartridge_format import (
    CART_HEADER,
    TRAILER_HEADER,
    TRAILER_MAGIC,
    TRAILER_VERSION,
    legacy_payload_end,
)

MAGIC = b"PRG32SAV"
VERSION = 1
HEADER = struct.Struct("<8sHHIIIIIII8s64s")
HEADER_SIZE = 112
CRC_START = 20
FLAG_DELETED = 1

SLOT_COUNT = 9
MAX_SIZE = 16384
APP_QUOTA = 65536
APP_ID_SIZE = 64

assert HEADER.size == HEADER_SIZE


class SaveFormatError(ValueError):
    """The bytes are not a valid `.prg32sav` container."""


@dataclass(frozen=True)
class SaveContainer:
    app_id: str
    slot: int
    schema: int = 0
    payload: bytes = b""
    sequence: int = 0
    timestamp: int = 0
    flags: int = 0


def _check_app_id(app_id: str) -> bytes:
    raw = app_id.encode("ascii", errors="strict") if app_id.isascii() else None
    if raw is None or not 1 <= len(raw) < APP_ID_SIZE or any(b < 0x20 or b > 0x7E for b in raw):
        raise SaveFormatError(f"application identity must be 1 to {APP_ID_SIZE - 1} "
                              f"printable ASCII bytes: {app_id!r}")
    return raw


def pack(save: SaveContainer) -> bytes:
    """Return the container bytes for one save."""
    app_id = _check_app_id(save.app_id)
    if not 0 <= save.slot < SLOT_COUNT:
        raise SaveFormatError(f"slot must be 0 to {SLOT_COUNT - 1}: {save.slot}")
    if len(save.payload) > MAX_SIZE:
        raise SaveFormatError(f"payload is {len(save.payload)} bytes, at most {MAX_SIZE}")
    for name in ("schema", "sequence", "timestamp", "flags"):
        value = getattr(save, name)
        if not 0 <= value <= 0xFFFFFFFF:
            raise SaveFormatError(f"{name} must fit in 32 bits: {value}")
    header = bytearray(HEADER.pack(
        MAGIC, VERSION, HEADER_SIZE, len(save.payload), 0, save.flags, save.slot,
        save.schema, save.sequence, save.timestamp, bytes(8), app_id,
    ))
    crc = zlib.crc32(bytes(header[CRC_START:]))
    crc = zlib.crc32(save.payload, crc)
    struct.pack_into("<I", header, 16, crc)
    return bytes(header) + save.payload


def unpack(data: bytes) -> SaveContainer:
    """Validate a container as untrusted input and return it."""
    if len(data) < HEADER_SIZE:
        raise SaveFormatError("shorter than a save header")
    (magic, version, header_size, length, crc, flags, slot, schema, sequence,
     timestamp, reserved, app_id) = HEADER.unpack_from(data, 0)
    if magic != MAGIC:
        raise SaveFormatError("not a .prg32sav container (bad magic)")
    if version != VERSION or header_size != HEADER_SIZE:
        raise SaveFormatError(f"unsupported container version {version}, header {header_size}")
    if length > MAX_SIZE or len(data) != HEADER_SIZE + length:
        raise SaveFormatError(f"payload length {length} does not match {len(data) - HEADER_SIZE} bytes")
    if not 0 <= slot < SLOT_COUNT:
        raise SaveFormatError(f"slot {slot} out of range")
    if flags != 0:
        raise SaveFormatError(f"flags 0x{flags:x}: an exported save has none")
    if reserved != bytes(8):
        raise SaveFormatError("reserved bytes are not zero")
    end = app_id.find(b"\0")
    if end <= 0 or any(app_id[end:]):
        raise SaveFormatError("application identity is not NUL-terminated and padded")
    expected = zlib.crc32(data[CRC_START:])
    if crc != expected:
        raise SaveFormatError(f"CRC mismatch: stored 0x{crc:08x}, computed 0x{expected:08x}")
    name = app_id[:end].decode("ascii", errors="replace")
    _check_app_id(name)
    return SaveContainer(name, slot, schema, bytes(data[HEADER_SIZE:]), sequence, timestamp, flags)


# ---- Application identity (prg32_cart.c, set_app_id_locked) ----

def _meta_json_id(text: bytes) -> str | None:
    """The firmware's scanner: the top-level "id" string, or None.

    A port of meta_json_id() in components/prg32/prg32_cart.c, kept
    statement for statement so that hosts name an application exactly as
    the console does (escapes, nesting, and length limits included)."""
    expect_key, in_key, expect_colon, expect_value, in_id, other = range(6)
    state = other
    depth = 0
    in_string = escape = False
    key = bytearray()
    key_is_id = False
    out = bytearray()
    for byte in text:
        ch = chr(byte)
        if state == in_id:
            if ch == '"':
                return out.decode("ascii") if out else None
            if ch == "\\" or byte < 0x20 or byte > 0x7E or len(out) + 1 >= APP_ID_SIZE:
                return None
            out.append(byte)
            continue
        if state == in_key:
            if escape:
                escape = False
                key_is_id = False
            elif ch == "\\":
                escape = True
            elif ch == '"':
                key_is_id = key_is_id and bytes(key) == b"id"
                state = expect_colon
            elif len(key) < 4:
                key.append(byte)
            else:
                key_is_id = False
            continue
        if in_string:
            if escape:
                escape = False
            elif ch == "\\":
                escape = True
            elif ch == '"':
                in_string = False
            continue
        if ch in " \n\r\t":
            continue
        if depth == 1 and state == expect_key and ch == '"':
            state = in_key
            key = bytearray()
            key_is_id = True
            continue
        if depth == 1 and state == expect_colon:
            state = expect_value if ch == ":" else other
            continue
        if depth == 1 and state == expect_value:
            if key_is_id:
                if ch != '"':
                    return None
                state = in_id
                out = bytearray()
                continue
            state = other
        if ch == '"':
            in_string = True
        elif ch in "{[":
            depth += 1
            if depth == 1 and ch == "{":
                state = expect_key
        elif ch in "}]":
            depth -= 1
            if depth <= 0:
                return None
        elif ch == "," and depth == 1:
            state = expect_key
    return None


def application_identity(image: bytes) -> str:
    """The identity a console gives the cartridge image: its META "id", or
    "name:" and the header name (docs/software/save_abi.md)."""
    name = CART_HEADER.unpack_from(image, 0)[-1].split(b"\0", 1)[0]
    fallback = "name:" + name.decode("latin-1")
    offset = legacy_payload_end(image)
    if len(image) - offset < TRAILER_HEADER.size:
        return fallback
    magic, version, count, size = TRAILER_HEADER.unpack_from(image, offset)
    if magic != TRAILER_MAGIC or version != TRAILER_VERSION or size < TRAILER_HEADER.size \
            or size > len(image) - offset:
        return fallback
    pos = TRAILER_HEADER.size
    for _ in range(count):
        if pos + 8 > size:
            break
        kind, length = struct.unpack_from("<4sI", image, offset + pos)
        pos += 8
        if length > size - pos:
            break
        if kind == b"META":
            found = _meta_json_id(image[offset + pos:offset + pos + length])
            return found if found is not None else fallback
        pos += length
    return fallback
