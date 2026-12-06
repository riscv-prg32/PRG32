"""The input trace over HTTP (Phase E increment 10).

A board reached only over Wi-Fi, such as an ESP32-C6 whose native USB carries
buttons, runs the trace with `input-trace --url`. The tool then uploads and
runs the cartridge (POST /api/games, /api/games/select), presses keys
(POST /api/key), types (POST /api/type) and reads the cartridge's save with
the save routes this increment adds (GET /api/saves/export, POST
/api/saves/delete). These checks cover the routes in the HTTP server, their
query decoding (compiled for the computer), and the whole command against a
local server that answers like the firmware. QEMU starts no HTTP server
outside multiplayer and setup, so the routes are checked on a board. See
docs/software/input_trace.md#over-http and docs/software/api.md#saves.
"""

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from unittest import mock
from urllib.parse import parse_qs, urlsplit

from prg32 import input_trace as it
from prg32.save.prg32sav import SaveContainer, pack

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from test_input_trace import events_from_trace, expected_lines, pack_record  # noqa: E402

HTTP = (ROOT / "components" / "prg32" / "prg32_http_games.c").read_text(encoding="utf-8")
NEW_ROUTES = ("/api/saves/export", "/api/saves/delete")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


class FakeBoard(BaseHTTPRequestHandler):
    """The routes the trace uses, answered as the firmware answers them. The
    save holds the expected trace once the script's last step has arrived."""

    requests: list[tuple[str, str, dict, bytes]] = []
    save: bytes | None = None
    final: bytes = b""
    steps_left = 0
    old_firmware = False

    def do_GET(self) -> None:  # noqa: N802 (http.server's name)
        cls = type(self)
        path, query = self._record(b"")
        if path == "/api":
            paths = ["/api/key", "/api/type"] + ([] if cls.old_firmware else list(NEW_ROUTES))
            endpoints = [{"method": "GET", "path": p, "available": True} for p in paths]
            self._send(200, json.dumps({"endpoints": endpoints}).encode(), "application/json")
        elif path == "/api/saves/export" and self._save_query(query):
            if cls.save is None:
                self._send(404, b"save not found", "text/plain")
            else:
                self._send(200, cls.save, "application/octet-stream")
        else:
            self._send(400, b"invalid save request", "text/plain")

    def do_POST(self) -> None:  # noqa: N802
        cls = type(self)
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        path, query = self._record(body)
        if path == "/api/saves/delete" and self._save_query(query):
            deleted = cls.save is not None
            cls.save = None
            self._send(200, json.dumps({"ok": True, "deleted": deleted}).encode(), "application/json")
        elif path == "/api/games/select":
            # The cartridge starts and writes an empty record.
            cls.save = container(pack_record([], it.GameState()))
            self._send(200, b'{"ok":true}', "application/json")
        elif path in ("/api/games", "/api/key", "/api/type"):
            if path != "/api/games":
                cls.steps_left -= 1
                if cls.steps_left == 0:
                    cls.save = cls.final
            reply = {"ok": True, "typed": 0, "pending": 0} if path == "/api/type" else {"ok": True}
            self._send(200, json.dumps(reply).encode(), "application/json")
        else:
            self._send(400, b"invalid save request", "text/plain")

    def _record(self, body: bytes) -> tuple[str, dict]:
        parts = urlsplit(self.path)
        query = parse_qs(parts.query, keep_blank_values=True)
        type(self).requests.append((self.command, parts.path, query, body))
        return parts.path, query

    @staticmethod
    def _save_query(query: dict) -> bool:
        return query.get("app") == [it.APP_ID] and query.get("slot") == [str(it.SAVE_SLOT)]

    def _send(self, code: int, body: bytes, kind: str) -> None:
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        pass


def container(payload: bytes) -> bytes:
    return pack(SaveContainer(app_id=it.APP_ID, slot=it.SAVE_SLOT, payload=payload))


def expected_container() -> bytes:
    events = events_from_trace(expected_lines())
    return container(pack_record(events, it.replay(events)))


class CommandOverHttpTests(unittest.TestCase):
    def setUp(self) -> None:
        self.script = it.read_script(it.DEFAULT_SCRIPT)
        steps = [s for s in self.script.steps if "key" in s or "type" in s]
        FakeBoard.requests, FakeBoard.save, FakeBoard.old_firmware = [], None, False
        FakeBoard.final, FakeBoard.steps_left = expected_container(), len(steps)
        self.server = HTTPServer(("127.0.0.1", 0), FakeBoard)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.url = f"http://127.0.0.1:{self.server.server_port}"
        self.temp = Path(tempfile.mkdtemp())
        self.cartridge = self.temp / "input-trace.prg32"
        self.cartridge.write_bytes(b"PRG32 cartridge bytes")

    def tearDown(self) -> None:
        self.server.shutdown()
        self.server.server_close()
        shutil.rmtree(self.temp)

    def args(self, **changes) -> argparse.Namespace:
        values = dict(script=str(it.DEFAULT_SCRIPT), expected=None, cartridge=str(self.cartridge),
                      slot="cart5", out=None, keep_save=False, port=None, url=self.url,
                      baud="115200", timeout=5.0, port_required=True)
        values.update(changes)
        return argparse.Namespace(**values)

    def run_cli(self, args: argparse.Namespace) -> None:
        with mock.patch.object(it.time, "sleep"), mock.patch("builtins.print"), \
                mock.patch("prg32.esp32c6.find_port.resolve_port") as resolve:
            it.input_trace_cli(args)
        resolve.assert_not_called()

    def test_the_default_trace_runs_over_http(self) -> None:
        self.run_cli(self.args())
        calls = [(method, path) for method, path, _, _ in FakeBoard.requests]
        self.assertEqual(calls[:4], [("GET", "/api"), ("POST", "/api/saves/delete"),
                                     ("POST", "/api/games"), ("POST", "/api/games/select")])
        self.assertEqual(calls[-1], ("POST", "/api/saves/delete"))
        upload = FakeBoard.requests[2]
        self.assertEqual(upload[2], {"slot": ["cart5"]})
        self.assertEqual(upload[3], self.cartridge.read_bytes())
        self.assertEqual(FakeBoard.requests[3][2], {"slot": ["cart5"]})
        # Every key step is one POST /api/key with the step's keys and hold.
        presses = [json.loads(body) for _, path, _, body in FakeBoard.requests if path == "/api/key"]
        expected = [{"action": "press", "keys": s["key"], "hold_ms": s["hold_ms"]}
                    for s in self.script.steps if "key" in s]
        self.assertEqual(presses, expected)
        typed = "".join(json.loads(body)["text"] for _, path, _, body in FakeBoard.requests
                        if path == "/api/type")
        self.assertEqual(typed, "".join(s["type"] for s in self.script.steps if "type" in s))
        self.assertIsNone(FakeBoard.save)

    def test_keep_save(self) -> None:
        self.run_cli(self.args(keep_save=True))
        self.assertEqual(FakeBoard.save, FakeBoard.final)

    def test_a_different_trace_fails(self) -> None:
        events = events_from_trace(expected_lines())[:-1]
        FakeBoard.final = container(pack_record(events, it.replay(events)))
        with self.assertRaisesRegex(SystemExit, "input trace FAILED"):
            self.run_cli(self.args())

    def test_old_firmware_is_named(self) -> None:
        FakeBoard.old_firmware = True
        with self.assertRaisesRegex(SystemExit, "before Phase E increment 10"):
            self.run_cli(self.args())
        self.assertEqual([path for _, path, _, _ in FakeBoard.requests], ["/api"])

    def test_p4_needs_port_or_url(self) -> None:
        with self.assertRaisesRegex(SystemExit, "give --port"):
            it.open_transport(self.args(url=None))

    def test_a_protocol_client_is_still_accepted(self) -> None:
        # Committed evidence scripts pass a ProtocolClient to these helpers.
        client = mock.Mock(spec=["close"])
        with mock.patch("prg32.usb_protocol.save_export", return_value=expected_container()) as export:
            record = it._settled_record(client, seconds=0.0)
        export.assert_called_with(client, it.APP_ID, it.SAVE_SLOT)
        self.assertEqual(it.format_trace(record), expected_lines())


class FirmwareRouteTests(unittest.TestCase):
    def test_routes_registered_and_listed(self) -> None:
        index = function_body(HTTP, "static esp_err_t send_api_index")
        for path, method, handler in (("/api/saves/export", "HTTP_GET", "get_save_export"),
                                      ("/api/saves/delete", "HTTP_POST", "post_save_delete")):
            self.assertRegex(HTTP, rf'\.uri = "{path}",\s*\.method = {method},\s*\.handler = {handler}\b')
            self.assertIn(f'\\"path\\":\\"{path}\\"', index)
        registered = HTTP.count("httpd_register_uri_handler(") + 2  # prg32_http_scores.c
        limit = int(re.search(r"cfg\.max_uri_handlers = (\d+);", HTTP).group(1))
        self.assertLessEqual(registered, limit)
        self.assertIn(f"{registered} handlers are registered", HTTP)

    def test_routes_use_the_save_host_api(self) -> None:
        # The same calls as the device protocol's SAVE messages, so the rules
        # (identity, slot, container) are shared.
        self.assertIn("prg32_save_host_export(", function_body(HTTP, "static uint8_t *read_save("))
        self.assertIn("prg32_save_host_delete(",
                      function_body(HTTP, "static esp_err_t post_save_delete(httpd_req_t *req)"))
        export = function_body(HTTP, "static esp_err_t get_save_export(httpd_req_t *req)")
        self.assertIn('httpd_resp_set_type(req, "application/octet-stream");', export)
        self.assertNotIn("POST", export)


QUERY_TEST = r"""
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
%s
static int check(const char *in, bool ok, const char *out) {
    char text[64];
    strcpy(text, in);
    bool got = percent_decode(text);
    if (got != ok || (ok && strcmp(text, out) != 0)) {
        printf("FAIL %%s -> %%d %%s\n", in, got, text);
        return 1;
    }
    return 0;
}
int main(void) {
    int failures = 0;
    failures += check("name%%3Ainput-trace", true, "name:input-trace");
    failures += check("a+b%%20c", true, "a b c");
    failures += check("plain", true, "plain");
    failures += check("%%7e%%7E", true, "~~");
    failures += check("bad%%", false, "");
    failures += check("bad%%4", false, "");
    failures += check("bad%%zz", false, "");
    failures += check("nul%%00", false, "");
    puts(failures ? "failed" : "ok");
    return failures;
}
"""


@unittest.skipUnless(shutil.which("cc"), "needs a C compiler")
class QueryDecodingTests(unittest.TestCase):
    def test_percent_decode(self) -> None:
        source = QUERY_TEST % function_body(HTTP, "static bool percent_decode(char *text)")
        with tempfile.TemporaryDirectory() as temp:
            c_file, binary = Path(temp) / "decode.c", Path(temp) / "decode"
            c_file.write_text(source, encoding="utf-8")
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(c_file), "-o", str(binary)],
                           check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout)

    def test_slot_and_app_rules(self) -> None:
        body = function_body(HTTP, "static bool save_query(")
        self.assertIn("number >= PRG32_SAVE_SLOT_COUNT", body)
        self.assertIn("strlen(encoded) >= app_size", body)
        self.assertIn("encoded[0] == '\\0'", body)


if __name__ == "__main__":
    unittest.main()
