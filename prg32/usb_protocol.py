"""PRG32 runtime upload protocol shared by hardware, QEMU, and PRG32-Qt.

Frames are self-synchronising because the eight-byte magic may be searched for
in a stream that also contains ordinary firmware log output.  All integer
fields are little endian and every payload is protected by CRC-32.
"""

from __future__ import annotations

import json
import socket
import struct
import time
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

MAGIC = b"PRG32IO\x00"
VERSION = 1
HEADER = struct.Struct("<8sBBHIII")
MAX_PAYLOAD = 16 * 1024

HELLO = 0x01
UPLOAD_BEGIN = 0x02
UPLOAD_DATA = 0x03
UPLOAD_END = 0x04
RUN = 0x05
DEBUG = 0x06
PERFORMANCE_GET = 0x07
WIFI_SCAN = 0x08
WIFI_SET = 0x09
WIFI_FORGET = 0x0A
KEY = 0x0B
SAVE_LIST = 0x0C
SAVE_EXPORT = 0x0D
SAVE_IMPORT = 0x0E
SAVE_DELETE = 0x0F
AUDIO_SELFTEST = 0x10
AUDIO_STRESS = 0x11
TYPE = 0x12
STATUS = 0x80
RESULT_DATA = 0x81
SAVE_DATA = 0x82

# Header flag bit 0 marks the final response chunk.  On PERFORMANCE_GET
# requests the same bit asks the firmware to restart the result stream.
FLAG_FINAL = 0x0001
FLAG_RESTART = 0x0001
# Header flag bit 1 on SAVE_IMPORT: the chunk repeats one whose reply was lost.
FLAG_RESEND = 0x0002
MAX_CHUNK = 4096
COMMANDS = ("store", "run", "debug", "performance")

# Keys of firmware without a HELLO "keys" list. Newer firmware reports its own.
KEYS = ("LEFT", "RIGHT", "UP", "DOWN", "A", "B", "START", "C", "D", "L", "R")
# START and SELECT are two names for one button (PRG32_BTN_SELECT).
KEY_ALIASES = {"SELECT": "START"}
KEY_HOLD_DEFAULT_MS = 200
KEY_HOLD_MAX_MS = 60000
# TYPE (docs/software/usb_protocol.md#type-messages): characters per request,
# the firmware's PRG32_TYPE_MAX_CHARS, and the characters it types besides
# printable ASCII (32 to 126). Carriage returns are sent as newlines.
TYPE_MAX_CHARS = 32
TYPE_CONTROL_CHARS = {"\n": "Enter", "\b": "Backspace", "\t": "Tab", "\x1b": "Escape", "\x7f": "Delete"}
# The refusal while the typed-key queue has no room for a request's text.
TYPE_QUEUE_FULL = "typed keys not read yet"

# SAVE_DATA payloads start with offset, total size, and sequence.
SAVE_DATA_PREFIX = struct.Struct("<III")
# Saves are stored in flash; a write may first compact the save region, which
# erases a 256 KiB bank on the ESP32-C6 and can take seconds.
SAVE_TIMEOUT = 30.0
# The audio self-test renders 16 s of audio on the device before it answers.
AUDIO_SELFTEST_TIMEOUT = 120.0
# The audio stress test runs 1 to 600 s; a request starts, stops or reads it
# and is answered at once.
AUDIO_STRESS_MAX_SECONDS = 600


@dataclass(frozen=True)
class Frame:
    message_type: int
    request_id: int
    payload: bytes
    flags: int = 0


def encode_frame(frame: Frame) -> bytes:
    if len(frame.payload) > MAX_PAYLOAD:
        raise ValueError(f"protocol payload exceeds {MAX_PAYLOAD} bytes")
    checksum = zlib.crc32(frame.payload) & 0xFFFFFFFF
    return HEADER.pack(
        MAGIC,
        VERSION,
        frame.message_type,
        frame.flags,
        frame.request_id,
        len(frame.payload),
        checksum,
    ) + frame.payload


class FrameDecoder:
    """Incrementally recover valid protocol frames from a noisy byte stream."""

    def __init__(self) -> None:
        self._buffer = bytearray()

    def feed(self, data: bytes) -> list[Frame]:
        self._buffer.extend(data)
        frames: list[Frame] = []
        while True:
            start = self._buffer.find(MAGIC)
            if start < 0:
                keep = min(len(self._buffer), len(MAGIC) - 1)
                del self._buffer[: len(self._buffer) - keep]
                break
            if start:
                del self._buffer[:start]
            if len(self._buffer) < HEADER.size:
                break
            magic, version, kind, flags, request_id, size, checksum = HEADER.unpack_from(self._buffer)
            if magic != MAGIC or version != VERSION or size > MAX_PAYLOAD:
                del self._buffer[0]
                continue
            frame_size = HEADER.size + size
            if len(self._buffer) < frame_size:
                break
            payload = bytes(self._buffer[HEADER.size:frame_size])
            del self._buffer[:frame_size]
            if zlib.crc32(payload) & 0xFFFFFFFF != checksum:
                continue
            frames.append(Frame(kind, request_id, payload, flags))
        return frames


class _SocketStream:
    def __init__(self, endpoint: str, timeout: float) -> None:
        host, separator, port_text = endpoint.rpartition(":")
        if not separator or not host:
            raise SystemExit("socket port must use HOST:PORT")
        self._socket = socket.create_connection((host, int(port_text)), timeout=timeout)
        self._socket.settimeout(0.2)

    def write(self, data: bytes) -> int:
        self._socket.sendall(data)
        return len(data)

    def read(self, size: int) -> bytes:
        try:
            return self._socket.recv(size)
        except socket.timeout:
            return b""

    def close(self) -> None:
        self._socket.close()


def open_stream(port: str, baud: int, timeout: float):
    """Open a physical serial port or a TCP stream used by QEMU/PRG32-Qt."""
    if port.startswith("socket://"):
        return _SocketStream(port.removeprefix("socket://"), timeout)
    try:
        import serial
    except ImportError as exc:
        raise SystemExit("USB runtime upload requires pyserial; install the PRG32 package dependencies") from exc
    # Leave DTR and RTS in the state the operating system asserts at open and
    # never change them.  The ESP32-C6 USB Serial/JTAG (and the usual
    # auto-reset circuit on USB-UART boards) resets the chip when RTS is
    # asserted while DTR is not.  Requesting dtr=False/rts=False makes pyserial
    # clear DTR first, passing through exactly that state, so every connection
    # restarted the firmware.  Both lines asserted, and the simultaneous release
    # at close, leave the running firmware untouched (verified on breadboard1).
    stream = serial.Serial()
    stream.port = port
    stream.baudrate = baud
    stream.timeout = 0.2
    stream.write_timeout = timeout
    stream.open()
    return stream


class ProtocolClient:
    def __init__(self, stream, timeout: float = 10.0) -> None:
        self.stream = stream
        self.timeout = timeout
        self.decoder = FrameDecoder()
        self.request_id = 0

    def close(self) -> None:
        self.stream.close()

    def _read_available(self) -> bytes:
        """Return bytes as soon as any arrive.

        pyserial's ``read(n)`` waits for n bytes or the 0.2 s port timeout, so
        reading a fixed 4096 bytes added that timeout to every reply.
        """
        waiting = getattr(self.stream, "in_waiting", None)
        if waiting is None:
            return self.stream.read(4096)
        return self.stream.read(waiting or 1)

    def request(
        self,
        message_type: int,
        payload: bytes = b"",
        *,
        timeout: float | None = None,
        flags: int = 0,
    ) -> Frame:
        self.request_id += 1
        request_id = self.request_id
        self.stream.write(encode_frame(Frame(message_type, request_id, payload, flags)))
        deadline = time.monotonic() + (self.timeout if timeout is None else timeout)
        while time.monotonic() < deadline:
            for frame in self.decoder.feed(self._read_available()):
                if frame.request_id == request_id:
                    return frame
        raise SystemExit(f"PRG32 device did not answer protocol request {request_id}")

    def request_json(self, message_type: int, value: dict, *, timeout: float | None = None) -> dict:
        frame = self.request(
            message_type,
            json.dumps(value, separators=(",", ":"), sort_keys=True).encode("utf-8"),
            timeout=timeout,
        )
        try:
            result = json.loads(frame.payload.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise SystemExit("device returned an invalid protocol JSON response") from exc
        if not result.get("ok", False):
            raise SystemExit(result.get("error", "device rejected protocol request"))
        return result

    @staticmethod
    def require_status(frame: Frame) -> dict:
        if frame.message_type != STATUS:
            raise SystemExit("device returned an unexpected protocol response")
        try:
            result = json.loads(frame.payload.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise SystemExit("device returned an invalid protocol status") from exc
        if not result.get("ok", False):
            raise SystemExit(result.get("error", "device rejected protocol request"))
        return result


def cartridge_name(data: bytes, fallback: str) -> str:
    if len(data) >= 72 and data[:4] == b"PRG2":
        raw = data[40:72].split(b"\0", 1)[0]
        try:
            name = raw.decode("utf-8").strip()
        except UnicodeDecodeError:
            name = ""
        if name:
            return name
    return Path(fallback).stem


def hello(client: ProtocolClient) -> dict:
    """Return the device capabilities and runtime contract."""
    return client.request_json(HELLO, {})


def upload_cartridge(
    client: ProtocolClient,
    cartridge: str,
    data: bytes,
    slot: str,
    command: str = "store",
    chunk_size: int = 1024,
    progress: Callable[[int, int], None] | None = None,
) -> dict:
    """Upload a cartridge and optionally request run/debug/performance execution.

    ``progress`` is called with ``(received, total)`` after every chunk the
    device acknowledged.  A chunk whose reply is lost is sent once more; the
    firmware acknowledges an identical resend without writing it twice.
    """
    if command not in COMMANDS:
        raise SystemExit(f"unknown upload command {command!r}")
    if not 1 <= chunk_size <= MAX_CHUNK:
        raise SystemExit(f"chunk size must be 1..{MAX_CHUNK} bytes")
    begin = {
        "name": cartridge_name(data, cartridge),
        "slot": slot,
        "size": len(data),
        "crc32": zlib.crc32(data) & 0xFFFFFFFF,
        "command": command,
    }
    # Erasing a 128 KiB slot takes about a second on ESP32-C6 flash.
    client.request_json(UPLOAD_BEGIN, begin, timeout=15.0)
    for offset in range(0, len(data), chunk_size):
        chunk = data[offset:offset + chunk_size]
        payload = struct.pack("<I", offset) + chunk
        try:
            frame = client.request(UPLOAD_DATA, payload, timeout=min(5.0, client.timeout))
        except SystemExit:
            frame = client.request(UPLOAD_DATA, payload, timeout=10.0)
        status = client.require_status(frame)
        if progress is not None:
            progress(int(status.get("received", offset + len(chunk))), len(data))
    return client.request_json(UPLOAD_END, {"size": len(data)}, timeout=30.0)


def get_performance(client: ProtocolClient) -> bytes:
    """Retrieve the most recent performance JSON as ordered response chunks.

    The first request sets the restart flag so a transfer abandoned by an
    earlier host does not leave the firmware in the middle of the document.
    """
    frame = client.request(PERFORMANCE_GET, timeout=10.0, flags=FLAG_RESTART)
    output = bytearray()
    while True:
        if frame.message_type == STATUS:
            client.require_status(frame)
            raise SystemExit("device returned a status instead of performance data")
        if frame.message_type != RESULT_DATA:
            raise SystemExit("device returned an unexpected performance response")
        output.extend(frame.payload)
        if frame.flags & FLAG_FINAL:
            return bytes(output)
        frame = client.request(PERFORMANCE_GET, timeout=10.0)


def require_wifi(client: ProtocolClient) -> dict:
    """Return HELLO, or stop when the firmware has no Wi-Fi messages."""
    info = hello(client)
    if "wifi" not in info.get("capabilities", []):
        raise SystemExit(
            "this PRG32 firmware does not offer Wi-Fi over the device protocol "
            "(QEMU builds and firmware older than October 2026 do not)"
        )
    return info


def wifi_scan(client: ProtocolClient) -> dict:
    """Scan nearby networks; the reply also lists the stored network names."""
    return client.request_json(WIFI_SCAN, {}, timeout=30.0)


def wifi_set(client: ProtocolClient, ssid: str, password: str) -> dict:
    """Store and join a network. The firmware waits up to 20 s for an address
    and restores its previous Wi-Fi configuration if joining fails."""
    return client.request_json(WIFI_SET, {"ssid": ssid, "password": password}, timeout=60.0)


def wifi_forget(client: ProtocolClient, ssid: str) -> dict:
    """Erase a stored network and its password from the device."""
    return client.request_json(WIFI_FORGET, {"ssid": ssid}, timeout=30.0)


def require_keys(client: ProtocolClient) -> tuple[str, ...]:
    """Return the device's key names, or stop when it has no KEY message."""
    info = hello(client)
    if "keys" not in info.get("capabilities", []):
        raise SystemExit(
            "this PRG32 firmware does not accept key commands over the device "
            "protocol (PRG32-Qt and firmware older than this feature do not)"
        )
    return tuple(info.get("keys", KEYS))


def normalize_keys(names: list[str], allowed: tuple[str, ...] = KEYS) -> list[str]:
    """Upper-case key names and resolve aliases, refusing unknown ones."""
    keys = []
    for name in names:
        key = name.strip().upper()
        key = KEY_ALIASES.get(key, key)
        if key not in allowed:
            raise SystemExit(f"unknown key {name!r}; this device accepts: {', '.join(allowed)}")
        keys.append(key)
    return keys


def key_press(client: ProtocolClient, keys: list[str], hold_ms: int = KEY_HOLD_DEFAULT_MS) -> dict:
    """Press keys together. The firmware releases them after ``hold_ms``, once
    a read has returned them, so the reply comes back while they are still down."""
    if not 1 <= hold_ms <= KEY_HOLD_MAX_MS:
        raise SystemExit(f"hold time must be 1..{KEY_HOLD_MAX_MS} ms")
    return client.request_json(KEY, {"action": "press", "keys": keys, "hold_ms": hold_ms})


def key_release(client: ProtocolClient, keys: list[str] | None = None) -> dict:
    """Release the given keys early, or every remote key when none is given."""
    return client.request_json(KEY, {"action": "release", "keys": keys or []})


def key_sequence(
    client: ProtocolClient,
    steps: list[list[str]],
    hold_ms: int = KEY_HOLD_DEFAULT_MS,
    gap_ms: int = 100,
) -> None:
    """Press each step in turn, waiting so a game sees it go down and come up."""
    for index, keys in enumerate(steps):
        key_press(client, keys, hold_ms)
        if index + 1 < len(steps):
            time.sleep((hold_ms + gap_ms) / 1000.0)


# ---- Typed text (docs/software/usb_protocol.md, "Type messages") ----

def require_type(client: ProtocolClient) -> dict:
    """Return HELLO, or stop when the firmware has no TYPE message."""
    info = hello(client)
    if "type" not in info.get("capabilities", []):
        raise SystemExit(
            "this PRG32 firmware does not accept typed text over the device "
            "protocol (firmware before Phase E increment 5 and PRG32-Qt do not)"
        )
    return info


def type_chunks(text: str) -> list[str]:
    """Split text into TYPE requests, refusing characters the firmware cannot
    type. A carriage return, alone or before a newline, becomes one newline."""
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    for index, char in enumerate(text):
        if not (" " <= char <= "~" or char in TYPE_CONTROL_CHARS):
            raise SystemExit(
                f"cannot type {char!r} (character {index + 1}): only printable ASCII, "
                "newline, tab, backspace, escape, and delete")
    return [text[i:i + TYPE_MAX_CHARS] for i in range(0, len(text), TYPE_MAX_CHARS)]


def type_request(client: ProtocolClient, chunk: str) -> dict:
    """Send one TYPE request; return the device's reply, refused or not."""
    frame = client.request(TYPE, json.dumps({"text": chunk}, separators=(",", ":")).encode("utf-8"))
    try:
        return json.loads(frame.payload.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise SystemExit("device returned an invalid protocol JSON response") from exc


def type_text_with(send: Callable[[str], dict], text: str, *, wait: float = 10.0,
                   poll: float = 0.05) -> int:
    """Type text through ``send``, which takes one piece of up to
    TYPE_MAX_CHARS characters and returns the device's reply: the TYPE
    message (:func:`type_request`) or ``POST /api/type``. When the device's
    queue is full, wait for the cartridge to read it, for at most ``wait``
    seconds without progress. Returns the characters typed."""
    chunks = type_chunks(text)
    total = sum(len(chunk) for chunk in chunks)
    typed = 0
    for chunk in chunks:
        deadline = time.monotonic() + wait
        while True:
            reply = send(chunk)
            if reply.get("ok"):
                typed += int(reply.get("typed", len(chunk)))
                break
            error = reply.get("error", "device rejected protocol request")
            if error != TYPE_QUEUE_FULL:
                raise SystemExit(error)
            if time.monotonic() >= deadline:
                raise SystemExit(
                    f"typed {typed} of {total} characters: nothing read the rest within "
                    f"{wait:g} s (is a cartridge that calls prg32_read_key() running?)")
            time.sleep(poll)
    return typed


def type_text(client: ProtocolClient, text: str, *, wait: float = 10.0,
              poll: float = 0.05) -> int:
    """Type text for prg32_read_key() with TYPE messages; see
    :func:`type_text_with`."""
    return type_text_with(lambda chunk: type_request(client, chunk), text, wait=wait, poll=poll)


# ---- Saves (docs/software/usb_protocol.md, "Save messages") ----

def require_saves(client: ProtocolClient) -> dict:
    """Return HELLO, or stop when the firmware has no save messages."""
    info = hello(client)
    if "saves" not in info.get("capabilities", []):
        raise SystemExit(
            "this PRG32 firmware does not transfer saves over the device protocol "
            "(firmware before save ABI 1.9 increment 2, and PRG32-Qt, do not)"
        )
    return info


def save_list(client: ProtocolClient, app: str | None = None) -> dict:
    """Return every save on the device, one page per request.

    The result is the first reply with ``saves`` holding the entries of every
    page. A save written between two pages can be missed or listed twice;
    an export checks the sequence, so that never mixes two versions.
    """
    request: dict = {}
    if app:
        request["app"] = app
    result: dict | None = None
    saves: list[dict] = []
    start = 0
    while True:
        reply = client.request_json(SAVE_LIST, {**request, "start": start}, timeout=SAVE_TIMEOUT)
        if result is None:
            result = reply
        saves.extend(reply.get("saves", []))
        if "next" not in reply:
            break
        if int(reply["next"]) <= start:
            raise SystemExit("device returned an invalid save list page")
        start = int(reply["next"])
    result["saves"] = saves
    result.pop("next", None)
    return result


def save_export(client: ProtocolClient, app: str, slot: int) -> bytes:
    """Read one save as its `.prg32sav` container bytes.

    The first piece names the save's sequence and every later request asks
    for it, so a save that changes during the export is refused instead of
    returned half old and half new; the export then starts again once.
    """
    for attempt in range(2):
        output = bytearray()
        sequence: int | None = None
        while True:
            request = {"app": app, "slot": slot, "offset": len(output)}
            if sequence is not None:
                request["sequence"] = sequence
            frame = client.request(SAVE_EXPORT, json.dumps(request, separators=(",", ":")).encode("utf-8"),
                                   timeout=SAVE_TIMEOUT)
            if frame.message_type == STATUS:
                status = json.loads(frame.payload.decode("utf-8") or "{}")
                if status.get("error") == "save changed during export" and attempt == 0:
                    break
                client.require_status(frame)
                raise SystemExit("device returned a status instead of save data")
            if frame.message_type != SAVE_DATA or len(frame.payload) < SAVE_DATA_PREFIX.size:
                raise SystemExit("device returned an unexpected save response")
            offset, total, piece_sequence = SAVE_DATA_PREFIX.unpack_from(frame.payload)
            data = frame.payload[SAVE_DATA_PREFIX.size:]
            if offset != len(output) or (sequence is not None and piece_sequence != sequence) \
                    or len(output) + len(data) > total:
                raise SystemExit("device returned save data out of order")
            sequence = piece_sequence
            output.extend(data)
            if frame.flags & FLAG_FINAL:
                if len(output) != total:
                    raise SystemExit("device ended a save export early")
                return bytes(output)
            if not data:
                raise SystemExit("device returned an empty save piece")
    raise SystemExit("the save kept changing during the export; try again")


def save_import(
    client: ProtocolClient,
    container: bytes,
    chunk_size: int = MAX_CHUNK,
    progress: Callable[[int, int], None] | None = None,
    check: bool = True,
) -> dict:
    """Store a `.prg32sav` container on the device and return the stored save.

    The container is validated here first (prg32.save.prg32sav.unpack); the
    device validates it again before writing. A chunk whose reply is lost is
    sent once more with FLAG_RESEND, which the device answers without storing
    the save twice. ``check=False`` sends it unchecked, so that a test can see
    the device refuse a malformed one (`save-limits`, Phase F increment 15).
    """
    from prg32.save.prg32sav import HEADER_SIZE, SaveFormatError, unpack

    try:
        if check:
            unpack(container)
    except SaveFormatError as exc:
        raise SystemExit(f"not a valid save: {exc}") from exc
    if not HEADER_SIZE <= chunk_size <= MAX_CHUNK:
        raise SystemExit(f"save chunk size must be {HEADER_SIZE}..{MAX_CHUNK} bytes")
    status: dict = {}
    for offset in range(0, len(container), chunk_size):
        payload = struct.pack("<I", offset) + container[offset:offset + chunk_size]
        try:
            frame = client.request(SAVE_IMPORT, payload)
        except SystemExit:
            # The device may still be storing (a compaction erases a bank):
            # the resend waits longer and is answered once the save is in.
            frame = client.request(SAVE_IMPORT, payload, timeout=SAVE_TIMEOUT, flags=FLAG_RESEND)
        status = client.require_status(frame)
        if progress is not None:
            progress(int(status.get("received", offset)), len(container))
    stored = status.get("stored")
    if not isinstance(stored, dict):
        raise SystemExit("device did not confirm the stored save")
    return stored


def save_delete(client: ProtocolClient, app: str, slot: int) -> bool:
    """Delete one save; False when there was none."""
    reply = client.request_json(SAVE_DELETE, {"app": app, "slot": slot}, timeout=SAVE_TIMEOUT)
    return bool(reply.get("deleted", False))


# ---- Audio self-test (docs/software/usb_protocol.md, "Audio self-test") ----

def audio_stress(client: ProtocolClient, *, seconds: int | None = None, stop: bool = False) -> dict:
    """Start, stop or read the device's audio stress test (Phase D increment 17).

    ``seconds`` (1 to 600) starts a run and returns at once; ``stop=True``
    asks a run to end early; neither only reads. Every reply is the run's
    status: ``state`` is ``running`` until it becomes ``done``, ``stopped``,
    ``aborted`` (a cartridge was loaded) or ``failed``. Refused while a
    cartridge runs. :func:`prg32.esp32c6.audio_stress_esp32c6.evaluate`
    checks a finished reply against the limits."""
    if seconds is not None and stop:
        raise ValueError("start or stop, not both")
    if seconds is not None and not 1 <= int(seconds) <= AUDIO_STRESS_MAX_SECONDS:
        raise SystemExit(f"--seconds must be 1 to {AUDIO_STRESS_MAX_SECONDS}")
    request: dict = {}
    if seconds is not None:
        request["seconds"] = int(seconds)
    elif stop:
        request["stop"] = True
    return client.request_json(AUDIO_STRESS, request)


def has_audio_stress(client: ProtocolClient) -> bool:
    return "audio_stress" in hello(client).get("capabilities", [])


def audio_selftest(client: ProtocolClient) -> dict:
    """Run the engine's self-test scenarios on the device and return its reply:
    ``outputs`` lists each output's golden ``file`` name, ``bytes`` and
    ``sha256``. Refused while a cartridge runs.

    The first request runs the test (seconds); the reply holds the outputs
    that fit in one frame and ``next``. Later requests, ``{"start": next}``,
    read the kept result without running again, and must name the same
    ``run``, or another host ran the test in between."""
    info = hello(client)
    if "audio_selftest" not in info.get("capabilities", []):
        raise SystemExit(
            "this PRG32 firmware has no audio self-test "
            "(firmware before Phase D increment 15, and PRG32-Qt, do not)"
        )
    result = client.request_json(AUDIO_SELFTEST, {}, timeout=AUDIO_SELFTEST_TIMEOUT)
    outputs = list(result.get("outputs", []))
    while "next" in result:
        start = int(result["next"])
        if start <= 0 or start != len(outputs):
            raise SystemExit("device returned an invalid audio self-test page")
        page = client.request_json(AUDIO_SELFTEST, {"start": start})
        if page.get("run") != result.get("run"):
            raise SystemExit("the audio self-test ran again while its result was read: try again")
        outputs.extend(page.get("outputs", []))
        result = {**result, **{k: v for k, v in page.items() if k != "outputs"}}
        if "next" not in page:
            result.pop("next", None)
    result["outputs"] = outputs
    return result
