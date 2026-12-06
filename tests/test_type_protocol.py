"""The device protocol's TYPE message (Phase E increment 5): the SDK client,
the ``type`` command, and their agreement with the firmware's sources.

The firmware's own rules (whole text or nothing, which characters type) are
tested in C by tests/hid_keyboard_mouse_test.c. See
docs/software/usb_protocol.md#type-messages.
"""

import argparse
import json
import re
import unittest
from pathlib import Path
from unittest import mock

from prg32.usb_protocol import (
    FLAG_FINAL,
    HELLO,
    STATUS,
    TYPE,
    TYPE_CONTROL_CHARS,
    TYPE_MAX_CHARS,
    TYPE_QUEUE_FULL,
    Frame,
    FrameDecoder,
    ProtocolClient,
    encode_frame,
    require_type,
    type_chunks,
    type_text,
)

ROOT = Path(__file__).resolve().parents[1]
QUEUE = 32  # PRG32_INPUT_KEY_QUEUE


class FakeTypeDevice:
    """In-memory firmware model: a typed-key queue that a cartridge empties
    after ``reads_after`` refused requests (never when it is None)."""

    def __init__(self, capabilities=("upload", "keys", "type"), queued=0, reads_after=None) -> None:
        self.decoder = FrameDecoder()
        self.pending = bytearray()
        self.capabilities = list(capabilities)
        self.queue: list[str] = ["?"] * queued
        self.typed: list[str] = []
        self.requests: list[str] = []
        self.refused = 0
        self.reads_after = reads_after

    def write(self, data: bytes) -> int:
        for frame in self.decoder.feed(data):
            if frame.message_type == HELLO:
                reply = {"ok": True, "capabilities": self.capabilities}
            else:
                assert frame.message_type == TYPE
                text = json.loads(frame.payload)["text"]
                self.requests.append(text)
                if len(text) > QUEUE - len(self.queue):
                    self.refused += 1
                    if self.reads_after is not None and self.refused >= self.reads_after:
                        self.queue.clear()  # the cartridge read every key
                    reply = {"ok": False, "error": TYPE_QUEUE_FULL}
                else:
                    self.queue.extend(text)
                    self.typed.append(text)
                    reply = {"ok": True, "typed": len(text), "pending": len(self.queue)}
            self.pending.extend(encode_frame(Frame(STATUS, frame.request_id, json.dumps(reply).encode(), FLAG_FINAL)))
        return len(data)

    def read(self, size: int) -> bytes:
        data = bytes(self.pending[:size])
        del self.pending[:size]
        return data

    def close(self) -> None:
        pass


class TypeChunkTests(unittest.TestCase):
    def test_long_text_is_split_into_requests_the_firmware_accepts(self) -> None:
        text = "x" * (TYPE_MAX_CHARS * 2 + 5)
        chunks = type_chunks(text)
        self.assertEqual([len(c) for c in chunks], [TYPE_MAX_CHARS, TYPE_MAX_CHARS, 5])
        self.assertEqual("".join(chunks), text)

    def test_carriage_returns_become_one_newline(self) -> None:
        self.assertEqual(type_chunks("a\r\nb\rc\n"), ["a\nb\nc\n"])

    def test_control_keys_are_accepted(self) -> None:
        self.assertEqual(type_chunks("\t\b\x1b\x7f ~"), ["\t\b\x1b\x7f ~"])

    def test_characters_the_firmware_cannot_type_are_refused_before_sending(self) -> None:
        for text in ("café", "a\x00b", "\x01"):
            with self.assertRaisesRegex(SystemExit, "cannot type"):
                type_chunks(text)


class TypeClientTests(unittest.TestCase):
    def test_text_is_sent_in_order(self) -> None:
        device = FakeTypeDevice()
        typed = type_text(ProtocolClient(device, timeout=1.0), "hello\n")
        self.assertEqual(typed, 6)
        self.assertEqual(device.typed, ["hello\n"])

    def test_a_full_queue_is_retried_until_the_cartridge_reads_it(self) -> None:
        device = FakeTypeDevice(queued=30, reads_after=3)
        with mock.patch("prg32.usb_protocol.time.sleep"):
            typed = type_text(ProtocolClient(device, timeout=1.0), "abc")
        self.assertEqual(typed, 3)
        self.assertEqual(device.refused, 3)
        self.assertEqual(device.typed, ["abc"])

    def test_a_queue_nobody_reads_stops_with_how_much_was_typed(self) -> None:
        device = FakeTypeDevice(queued=0)
        text = "y" * (TYPE_MAX_CHARS + 1)
        clock = iter(range(0, 1000, 5))
        with mock.patch("prg32.usb_protocol.time.sleep"), \
             mock.patch("prg32.usb_protocol.time.monotonic", side_effect=lambda: next(clock)):
            with self.assertRaisesRegex(SystemExit, f"typed {TYPE_MAX_CHARS} of {TYPE_MAX_CHARS + 1} characters"):
                type_text(ProtocolClient(device, timeout=100.0), text, wait=10.0)

    def test_other_refusals_stop_at_once(self) -> None:
        device = FakeTypeDevice()
        device.write = mock.Mock(side_effect=lambda data: _reply(device, data, {"ok": False, "error": "upload in progress"}))
        with self.assertRaisesRegex(SystemExit, "upload in progress"):
            type_text(ProtocolClient(device, timeout=1.0), "a")

    def test_firmware_without_capability_is_refused(self) -> None:
        with self.assertRaisesRegex(SystemExit, "does not accept typed text"):
            require_type(ProtocolClient(FakeTypeDevice(capabilities=("upload", "keys")), timeout=1.0))


def _reply(device: FakeTypeDevice, data: bytes, reply: dict) -> int:
    for frame in device.decoder.feed(data):
        device.pending.extend(encode_frame(Frame(STATUS, frame.request_id, json.dumps(reply).encode(), FLAG_FINAL)))
    return len(data)


class TypeCliTests(unittest.TestCase):
    def _run(self, device: FakeTypeDevice, text: list[str], enter=False, escapes=False) -> None:
        from prg32.esp32c6 import type_esp32c6
        args = argparse.Namespace(port="fake", baud="115200", timeout=1.0, text=text,
                                  enter=enter, escapes=escapes, wait=1.0)
        with mock.patch.object(type_esp32c6, "open_stream", return_value=device), \
             mock.patch("builtins.print"):
            type_esp32c6.type_esp32c6(args)

    def test_arguments_are_joined_and_enter_is_added(self) -> None:
        device = FakeTypeDevice()
        self._run(device, ["hello", "world"], enter=True)
        self.assertEqual(device.typed, ["hello world\n"])

    def test_escapes(self) -> None:
        device = FakeTypeDevice()
        self._run(device, [r"a\tb\bc\e\\\x7f\n"], escapes=True)
        self.assertEqual(device.typed, ["a\tb\bc\x1b\\\x7f\n"])

    def test_without_escapes_a_backslash_is_typed(self) -> None:
        device = FakeTypeDevice()
        self._run(device, [r"a\n"])
        self.assertEqual(device.typed, ["a\\n"])

    def test_unknown_escape_and_empty_text_are_refused_before_opening_the_port(self) -> None:
        from prg32.esp32c6 import type_esp32c6
        with self.assertRaisesRegex(SystemExit, "unknown escape"):
            type_esp32c6.decode_escapes(r"\q")
        with self.assertRaisesRegex(SystemExit, "give the text"):
            self._run(FakeTypeDevice(), [])

    def test_cli_is_registered_on_every_target(self) -> None:
        source = (ROOT / "prg32/prg32.py").read_text(encoding="utf-8")
        for target in ("esp32c6", "esp32p4", "qemu"):
            self.assertIn(f'{target}_sub.add_parser("type"', source)


class TypeConsistencyTests(unittest.TestCase):
    """The SDK's constants are the firmware's."""

    def setUp(self) -> None:
        component = ROOT / "components/prg32"
        self.protocol = (component / "prg32_usb_protocol.c").read_text(encoding="utf-8")
        self.request_h = (component / "prg32_key_request.h").read_text(encoding="utf-8")
        self.request_c = (component / "prg32_key_request.c").read_text(encoding="utf-8")
        self.common = (component / "prg32_input_common.c").read_text(encoding="utf-8")
        self.common_h = (component / "prg32_input_common.h").read_text(encoding="utf-8")

    def test_message_number_capability_and_limit(self) -> None:
        self.assertEqual(int(re.search(r"MESSAGE_TYPE = (0x[0-9A-Fa-f]+)", self.protocol).group(1), 16), TYPE)
        self.assertIn('\\"type\\"', self.protocol)
        self.assertIn(f"#define PRG32_TYPE_MAX_CHARS {TYPE_MAX_CHARS}u", self.request_h)
        self.assertIn(f"#define PRG32_INPUT_KEY_QUEUE {QUEUE}", self.common_h)

    def test_queue_full_refusal_text(self) -> None:
        self.assertIn(f'return "{TYPE_QUEUE_FULL}";', self.request_c)

    def test_control_characters(self) -> None:
        body = self.common[self.common.index("uint16_t prg32_input_type_char"):]
        body = body[:body.index("\n}\n")]
        cases = set(re.findall(r"case (\S+):", body))
        self.assertEqual(cases, {"'\\n'", "8", "'\\t'", "27", "127"})
        self.assertEqual(set(TYPE_CONTROL_CHARS), {"\n", "\b", "\t", "\x1b", "\x7f"})

    def test_type_is_rejected_during_an_upload(self) -> None:
        handler = self.protocol[self.protocol.index("static void handle_type("):]
        self.assertLess(handler.index('"upload in progress"'), handler.index("prg32_type_request_apply("))


if __name__ == "__main__":
    unittest.main()
