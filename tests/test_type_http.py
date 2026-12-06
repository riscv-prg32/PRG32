"""Typed text over HTTP (Phase E increment 9): POST /api/type.

The route shares the TYPE message's parser (prg32_type_request_apply in
prg32_key_request.c), whose rules are tested in C by
tests/hid_keyboard_mouse_test.c and whose client by tests/test_type_protocol.py.
These checks cover the route in the HTTP server, the HTTP client against a
local server that behaves like the firmware's, and the `type --url` option.
QEMU starts no HTTP server outside multiplayer and setup, so the route is
checked on a board. See docs/software/api.md#typed-text.
"""

import argparse
import json
import re
import threading
import unittest
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from unittest import mock

from prg32.esp32c6 import type_esp32c6 as cli
from prg32.usb_protocol import TYPE_MAX_CHARS, TYPE_QUEUE_FULL, type_text_with

ROOT = Path(__file__).resolve().parents[1]
HTTP = (ROOT / "components" / "prg32" / "prg32_http_games.c").read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


class FakeBoard(BaseHTTPRequestHandler):
    """POST /api/type as the firmware answers it: a 32-key queue that a
    cartridge empties after `reads_after` refusals."""

    queue: list[str] = []
    typed: list[str] = []
    refused = 0
    reads_after = 1
    missing = False

    def do_POST(self) -> None:  # noqa: N802 (http.server's name)
        cls = type(self)
        body = self.rfile.read(int(self.headers["Content-Length"]))
        if cls.missing or self.path != "/api/type":
            self.send_error(404)
            return
        text = json.loads(body)["text"]
        if len(text) > 32 - len(cls.queue):
            cls.refused += 1
            if cls.reads_after is not None and cls.refused >= cls.reads_after:
                cls.queue.clear()
            self._send(400, TYPE_QUEUE_FULL.encode(), "text/plain")
            return
        if text == "bad":
            self._send(400, b"cannot type character 0x07", "text/plain")
            return
        cls.queue.extend(text)
        cls.typed.append(text)
        self._send(200, json.dumps({"ok": True, "typed": len(text), "pending": len(cls.queue)}).encode(),
                   "application/json")

    def _send(self, code: int, body: bytes, kind: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        pass


class HttpClientTests(unittest.TestCase):
    def setUp(self) -> None:
        FakeBoard.queue, FakeBoard.typed, FakeBoard.refused = [], [], 0
        FakeBoard.reads_after, FakeBoard.missing = 1, False
        self.server = HTTPServer(("127.0.0.1", 0), FakeBoard)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.url = f"http://127.0.0.1:{self.server.server_port}"

    def tearDown(self) -> None:
        self.server.shutdown()
        self.server.server_close()

    def test_types_in_pieces_and_resends_while_full(self) -> None:
        FakeBoard.queue = ["?"] * 30
        text = "x" * 40
        typed = type_text_with(cli.http_type_sender(self.url), text, wait=5.0, poll=0.01)
        self.assertEqual(typed, 40)
        self.assertEqual(FakeBoard.typed, ["x" * TYPE_MAX_CHARS, "x" * 8])
        # Each piece met a full queue once: 30 waiting, then the first piece's 32.
        self.assertEqual(FakeBoard.refused, 2)

    def test_other_refusals_stop_at_once(self) -> None:
        with self.assertRaisesRegex(SystemExit, "cannot type character 0x07"):
            type_text_with(cli.http_type_sender(self.url), "bad", wait=5.0)

    def test_old_firmware_is_named(self) -> None:
        FakeBoard.missing = True
        with self.assertRaisesRegex(SystemExit, "before Phase E increment 9"):
            type_text_with(cli.http_type_sender(self.url), "a", wait=5.0)

    def test_cli_url(self) -> None:
        args = argparse.Namespace(text=["hi"], enter=True, escapes=False, wait=5.0,
                                  url=self.url, port=None, baud="115200", timeout=5.0)
        with mock.patch.object(cli, "resolve_port") as resolve:
            cli.type_esp32c6(args)
        resolve.assert_not_called()
        self.assertEqual(FakeBoard.typed, ["hi\n"])


class FirmwareRouteTests(unittest.TestCase):
    def test_route_registered_and_listed(self) -> None:
        self.assertIn('.uri = "/api/type"', HTTP)
        self.assertIn("httpd_register_uri_handler(server, &type_post)", HTTP)
        index = function_body(HTTP, "static esp_err_t send_api_index")
        self.assertIn('\\"path\\":\\"/api/type\\"', index)
        registered = HTTP.count("httpd_register_uri_handler(") + 2  # prg32_http_scores.c
        limit = int(re.search(r"cfg\.max_uri_handlers = (\d+);", HTTP).group(1))
        self.assertLessEqual(registered, limit)

    def test_handler_shares_the_type_rules(self) -> None:
        body = function_body(HTTP, "static esp_err_t post_type(httpd_req_t *req)")
        self.assertIn("prg32_type_request_apply(", body)
        self.assertNotIn("prg32_key_push", body)
        # Refusals are 400 with the shared error text; never a bare number.
        self.assertEqual(body.count("HTTPD_400_BAD_REQUEST"), 3)
        self.assertIn('{\\"ok\\":true,\\"typed\\":%u,\\"pending\\":%u}', body)
        # The body holds 32 characters written as six-byte \u escapes.
        self.assertIn("#define TYPE_BODY_MAX (PRG32_TYPE_MAX_CHARS * 6u + 32u)", HTTP)
        self.assertGreater(TYPE_MAX_CHARS * 6 + 32, len(json.dumps({"text": "\x01" * 32})))


class CommandTests(unittest.TestCase):
    def test_url_on_every_target(self) -> None:
        source = (ROOT / "prg32" / "prg32.py").read_text(encoding="utf-8")
        body = source[source.index("def add_type_command(parser, default_port):"):]
        body = body[:body.index("parser.set_defaults(func=type_esp32c6)")]
        self.assertIn('parser.add_argument("--url"', body)
        self.assertEqual(source.count("add_type_command(p, "), 3)

    def test_p4_needs_port_or_url(self) -> None:
        args = argparse.Namespace(text=["a"], enter=False, escapes=False, wait=1.0, url=None,
                                  port=None, baud="115200", timeout=1.0, port_required=True)
        with self.assertRaisesRegex(SystemExit, "give --port"):
            cli.type_esp32c6(args)


if __name__ == "__main__":
    unittest.main()
