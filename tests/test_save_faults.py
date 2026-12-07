"""Save store counters, saves over HTTP, and the board fault test (Phase F increment 3).

The firmware gains store counters (prg32_save_host_stats, reported in SAVE_LIST
as "store" and by GET /api/saves) and POST /api/saves/import, so a board
reached only over the network can list and import saves. `save-faults` times
commits and compactions on the board's flash and resets the chip during
compacting writes. These checks cover:

* the payload of a test save and its decoding, which must refuse a mixed save;
* the reset pulse, which must never assert DTR (download mode);
* the whole fault test against a model of a board, including one that loses a
  save, one that changes another application's save, and one that refuses the
  write after a reset, each failing alone;
* HttpSaves against a local server that answers like the firmware;
* the firmware sources: the counters, the routes, the /api index, the
  handler limit, and the same counter names in both replies.

The counters' behaviour on the store itself is the golden vector
tests/golden/expected/save_counters.txt. See docs/software/save_abi.md.
"""

import json
import re
import threading
import unittest
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from unittest import mock
from urllib.parse import parse_qs, urlsplit

from prg32.esp32c6 import save_faults_esp32c6 as sf
from prg32.save.prg32sav import HEADER_SIZE, SaveContainer, pack, unpack
from prg32.save.transfer import HttpSaves

ROOT = Path(__file__).resolve().parents[1]
PRG32 = ROOT / "components" / "prg32"
HTTP = (PRG32 / "prg32_http_games.c").read_text(encoding="utf-8")
PROTOCOL = (PRG32 / "prg32_usb_protocol.c").read_text(encoding="utf-8")
HOST_H = (PRG32 / "prg32_save_host.h").read_text(encoding="utf-8")
SAVE_C = (PRG32 / "prg32_save.c").read_text(encoding="utf-8")

SMALL = 600   # payload bytes in the model runs, to keep them fast


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


class ModelStore:
    """The store as save_abi.md describes it, with the counters the firmware
    reports. A compaction happens on the write that does not fit."""

    BANK = 262144

    def __init__(self) -> None:
        self.saves: dict[tuple[str, int], bytes] = {}
        self.end = 32
        self.generation = 1
        self.dirty = False
        self.compactions = 0
        self.appends = 0
        self.mounts = 1

    def live(self) -> int:
        return sum(sf.stored_size(len(data) - HEADER_SIZE) for data in self.saves.values())

    def store_info(self) -> dict:
        return {"bank": self.generation % 2, "generation": self.generation, "bank_size": self.BANK,
                "bank_end": self.end, "dirty": self.dirty, "mounts": self.mounts, "mount_us": 900,
                "formats": 0, "appends": self.appends, "append_last_us": 4000, "append_max_us": 5000,
                "compactions": self.compactions, "compact_last_us": 1_800_000,
                "compact_max_us": 1_900_000, "erase_last_us": 1_500_000, "erase_max_us": 1_600_000,
                "copied_last": self.live(), "failures": 0}

    def compact(self) -> None:
        self.end = 32 + self.live()
        self.generation += 1
        self.compactions += 1
        self.dirty = False

    def import_save(self, data: bytes) -> dict:
        save = unpack(data)
        need = sf.stored_size(len(save.payload))
        if self.dirty or self.end + need > self.BANK:
            self.compact()
        self.saves[(save.app_id, save.slot)] = data
        self.end += need
        self.appends += 1
        return {"app": save.app_id, "slot": save.slot, "size": len(save.payload)}


class ModelSaves:
    def __init__(self, store: ModelStore) -> None:
        self.model = store
        self.refuse_writes = False

    def require(self) -> dict:
        return {}

    def list(self, app=None) -> dict:
        saves = [{"app": a, "slot": s, "size": len(d) - HEADER_SIZE} for (a, s), d in self.model.saves.items()
                 if app is None or a == app]
        return {"ok": True, "saves": saves, "store": self.model.store_info()}

    def export(self, app: str, slot: int) -> bytes:
        if (app, slot) not in self.model.saves:
            raise SystemExit("save not found")
        return self.model.saves[(app, slot)]

    def import_save(self, data: bytes) -> dict:
        if self.refuse_writes:
            raise SystemExit("save storage error")
        return self.model.import_save(data)

    def delete(self, app: str, slot: int) -> bool:
        return self.model.saves.pop((app, slot), None) is not None

    def close(self) -> None:
        pass


def model_board(fault: str = "") -> tuple[sf.Board, ModelStore, ModelSaves]:
    """A board whose reset lands before the store commits for delays under
    half the reset window (the time a compacting write took) and after it
    otherwise. ``fault`` breaks one thing. Set ``board.test`` to the test."""
    store = ModelStore()
    store.saves[("name:Other", 4)] = pack(SaveContainer("name:Other", 4, 1, b"keep me"))
    store.end += sf.stored_size(7)
    saves = ModelSaves(store)
    def send_and_reset(data: bytes, delay: float) -> None:
        save = unpack(data)
        window = board.test.record["window_s"] / board.test.window_scale
        if delay >= 0.5 * window:
            store.import_save(data)            # the compaction and the commit finished
        elif delay > 0.2 * window:
            store.compact()                    # compacted, then stopped before the commit
            store.dirty = True
        if fault == "mix" and delay > 0:
            raw = bytearray(store.saves[(save.app_id, save.slot)])
            raw[-1] ^= 0xFF                    # a half-written save that reads as one
            store.saves[(save.app_id, save.slot)] = bytes(raw)
        if fault == "other":
            store.saves[("name:Other", 4)] = pack(SaveContainer("name:Other", 4, 1, b"changed"))
        if fault == "refuse":
            saves.refuse_writes = True
        store.mounts = 1

    board = sf.Board(saves, reset=lambda: None, send_and_reset=send_and_reset, wait_boot=lambda: None)
    return board, store, saves


def fast_clock():
    """time.monotonic for the model runs: a compacting write takes 1 s, any
    other 0.01 s, so the reset window is 1 s."""
    state = {"t": 0.0, "calls": 0}

    def monotonic() -> float:
        state["calls"] += 1
        state["t"] += 0.005
        return state["t"]
    return monotonic


class PayloadTests(unittest.TestCase):
    def test_round_trip_and_refusals(self):
        data = sf.container(1, 2, 7, SMALL)
        self.assertEqual(sf.decode_counter(data, 1, 2, SMALL), 7)
        self.assertIsNone(sf.decode_counter(data, 0, 2, SMALL), "another application")
        self.assertIsNone(sf.decode_counter(data, 1, 1, SMALL), "another slot")
        save = unpack(data)
        mixed = bytearray(save.payload)
        mixed[SMALL // 2:] = sf.payload(1, 2, 8, SMALL)[SMALL // 2:]   # half old, half new
        self.assertIsNone(sf.decode_counter(pack(SaveContainer(save.app_id, 2, sf.TEST_SCHEMA, bytes(mixed))),
                                            1, 2, SMALL))
        self.assertIsNone(sf.decode_counter(data[:-1], 1, 2, SMALL), "a damaged container")

    def test_full_size_is_the_largest_save(self):
        self.assertEqual(len(unpack(sf.container(0, 0, 0)).payload), 16384)
        self.assertEqual(sf.stored_size(16384), 16496)
        self.assertEqual(sf.stored_size(1), 116)

    def test_payloads_differ_between_writes(self):
        self.assertNotEqual(sf.payload(0, 0, 1, SMALL), sf.payload(0, 0, 2, SMALL))
        self.assertNotEqual(sf.payload(0, 0, 1, SMALL), sf.payload(0, 1, 1, SMALL))


class ResetPulseTests(unittest.TestCase):
    def test_rts_pulse_with_dtr_released(self):
        events = []

        class Stream:
            def __setattr__(self, name, value):
                events.append((name, value))

        with mock.patch.object(sf.time, "sleep"):
            sf.pulse_reset(Stream())
        self.assertEqual(events, [("dtr", False), ("rts", True), ("rts", False)])
        self.assertNotIn(("dtr", True), events, "DTR asserted with RTS released selects download mode")


class FaultTestModelTests(unittest.TestCase):
    def run_model(self, fault: str = "", resets: int = 5):
        board, store, saves = model_board(fault)
        test = sf.SaveFaultTest(board, compactions=2, resets=resets, size=SMALL, log=lambda _: None)
        board.test = test
        # A model bank of 262 KiB holds hundreds of small saves; shrink it so
        # compactions come every few writes.
        store.BANK = 32 + 8 * sf.stored_size(SMALL) + sf.stored_size(7)
        with mock.patch.object(sf.time, "monotonic", fast_clock()):
            record = test.run()
        return record, store

    def test_a_healthy_board_passes(self):
        record, store = self.run_model()
        self.assertTrue(record["passed"], record["problems"])
        self.assertEqual(len(record["compactions"]), 2)
        self.assertEqual(len(record["resets"]), 5)
        outcomes = {entry["outcome"] for entry in record["resets"]}
        self.assertEqual(outcomes, {"old", "new"}, "the delays span the write")
        self.assertEqual(sum(record["phases"].values()), 5)
        self.assertGreater(record["phases"]["committed"], 0)
        self.assertTrue(all(entry["next_write"] == "ok" for entry in record["resets"]))
        self.assertEqual(set(store.saves), {("name:Other", 4)}, "test saves deleted, the other kept")
        self.assertEqual(record["others"], 1)

    def test_resets_on_one_side_of_the_commit_fail(self):
        board, store, saves = model_board()
        # Every delay lands before the store commits: the window was too short.
        test = sf.SaveFaultTest(board, compactions=2, resets=4, window_scale=0.3, size=SMALL,
                                log=lambda _: None)
        board.test = test
        store.BANK = 32 + 8 * sf.stored_size(SMALL) + sf.stored_size(7)
        with mock.patch.object(sf.time, "monotonic", fast_clock()):
            record = test.run()
        self.assertFalse(record["passed"])
        self.assertTrue(any("both sides of the commit" in p for p in record["problems"]), record["problems"])

    def test_the_device_window_uses_the_store_counters(self):
        board, store, saves = model_board()
        board.window_from = "device"
        test = sf.SaveFaultTest(board, compactions=1, resets=0, size=SMALL, log=lambda _: None)
        board.test = test
        store.BANK = 32 + 8 * sf.stored_size(SMALL) + sf.stored_size(7)
        with mock.patch.object(sf.time, "monotonic", fast_clock()):
            record = test.run()
        # compact 1.8 s + commit 4 ms in the model's counters, times 1.5
        self.assertAlmostEqual(record["window_s"], 1.5 * 1.804, places=3)

    def test_a_mixed_save_fails(self):
        record, _ = self.run_model("mix")
        self.assertFalse(record["passed"])
        self.assertTrue(any("neither old" in p for p in record["problems"]), record["problems"])

    def test_a_changed_other_save_fails(self):
        record, _ = self.run_model("other", resets=1)
        self.assertFalse(record["passed"])
        self.assertTrue(any("differs from its copy" in p for p in record["problems"]), record["problems"])

    def test_a_refused_write_after_the_reset_fails(self):
        board, store, saves = model_board("refuse")
        test = sf.SaveFaultTest(board, compactions=1, resets=1, size=SMALL, log=lambda _: None)
        board.test = test
        store.BANK = 32 + 8 * sf.stored_size(SMALL) + sf.stored_size(7)
        with mock.patch.object(sf.time, "monotonic", fast_clock()):
            record = test.run()   # the clean-up deletes still work
        self.assertFalse(record["passed"])
        self.assertIn("save storage error", record["resets"][0]["next_write"])

    def test_firmware_without_counters_is_named(self):
        board, store, saves = model_board()
        saves.list = lambda app=None: {"ok": True, "saves": []}
        with self.assertRaises(SystemExit) as caught:
            sf.SaveFaultTest(board, log=lambda _: None).run()
        self.assertIn("increment 3", str(caught.exception))


class FakeFirmware(BaseHTTPRequestHandler):
    """GET /api/saves, /api/saves/export, POST /api/saves/import and
    /api/saves/delete, answered as prg32_http_games.c answers them."""

    store = ModelStore()

    def log_message(self, *args) -> None:
        pass

    def _send(self, code: int, body: bytes, kind: str = "application/json") -> None:
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _target(self):
        query = parse_qs(urlsplit(self.path).query)
        return query.get("app", [""])[0], int(query.get("slot", ["-1"])[0])

    def do_GET(self) -> None:  # noqa: N802
        path = urlsplit(self.path).path
        store = type(self).store
        if path == "/api":
            paths = ["/api/saves", "/api/saves/export", "/api/saves/import", "/api/saves/delete"]
            self._send(200, json.dumps({"endpoints": [{"path": p, "available": True} for p in paths]}).encode())
        elif path == "/api/saves":
            saves = [{"app": a, "slot": s, "size": len(d) - HEADER_SIZE, "schema": 0, "sequence": 1,
                      "timestamp": 0} for (a, s), d in store.saves.items()]
            reply = {"ok": True, "count": len(saves), "capacity": 262112, "used": store.live(),
                     "slots": 9, "max_size": 16384, "app_quota": 65536, "store": store.store_info(),
                     "saves": saves}
            self._send(200, json.dumps(reply).encode())
        elif path == "/api/saves/export":
            key = self._target()
            if key in store.saves:
                self._send(200, store.saves[key], "application/octet-stream")
            else:
                self._send(404, b"save not found", "text/plain")
        else:
            self._send(404, b"not found", "text/plain")

    def do_POST(self) -> None:  # noqa: N802
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        path = urlsplit(self.path).path
        store = type(self).store
        if path == "/api/saves/import":
            try:
                saved = store.import_save(body)
            except Exception:
                self._send(400, b"save CRC mismatch", "text/plain")
                return
            self._send(200, json.dumps({"ok": True, "saved": saved}).encode())
        elif path == "/api/saves/delete":
            deleted = store.saves.pop(self._target(), None) is not None
            self._send(200, json.dumps({"ok": True, "deleted": deleted}).encode())
        else:
            self._send(404, b"not found", "text/plain")


class HttpSavesTests(unittest.TestCase):
    def setUp(self):
        FakeFirmware.store = ModelStore()
        self.server = HTTPServer(("127.0.0.1", 0), FakeFirmware)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.saves = HttpSaves(f"http://127.0.0.1:{self.server.server_port}", 5.0)

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()

    def test_round_trip(self):
        self.saves.require()
        data = pack(SaveContainer("org.example.game", 3, 2, b"level 7"))
        self.assertEqual(self.saves.import_save(data)["slot"], 3)
        listed = self.saves.list()
        self.assertEqual([(s["app"], s["slot"]) for s in listed["saves"]], [("org.example.game", 3)])
        self.assertIn("compact_last_us", listed["store"])
        self.assertEqual(self.saves.export("org.example.game", 3), data)
        self.assertEqual(self.saves.list("name:Other")["saves"], [])
        self.assertTrue(self.saves.delete("org.example.game", 3))
        self.assertFalse(self.saves.delete("org.example.game", 3))

    def test_refusals_are_named(self):
        with self.assertRaises(SystemExit) as caught:
            self.saves.export("org.example.game", 1)
        self.assertIn("404", str(caught.exception))
        with self.assertRaises(SystemExit):
            self.saves.import_save(b"PRG32SAV damaged")   # refused before sending

    def test_old_firmware_is_named(self):
        with mock.patch.object(HttpSaves, "NEEDED", HttpSaves.NEEDED + ("/api/saves/missing",)):
            with self.assertRaises(SystemExit) as caught:
                self.saves.require()
        self.assertIn("increment 3", str(caught.exception))


class FirmwareSourceTests(unittest.TestCase):
    FIELDS = ("bank", "generation", "bank_size", "bank_end", "dirty", "mounts", "mount_us", "formats",
              "appends", "append_last_us", "append_max_us", "compactions", "compact_last_us",
              "compact_max_us", "erase_last_us", "erase_max_us", "copied_last", "failures",
              "skipped", "busy", "full_deletes")  # skipped: Phase F increment 11; busy: 12; full_deletes: 15

    def test_counters_declared_and_reported_by_both_links(self):
        struct_body = HOST_H[HOST_H.index("typedef struct {\n    uint32_t bank;"):HOST_H.index("} prg32_save_stats_t;")]
        declared = re.findall(r"uint32_t (\w+);", struct_body)
        self.assertEqual(tuple(declared), self.FIELDS)
        listing = function_body(PROTOCOL, "static void handle_save_list(")
        reply = function_body(HTTP, "static esp_err_t get_saves(")
        for name in self.FIELDS:
            self.assertIn(f'"{name}"', listing, name)
            self.assertIn(f'\\"{name}\\"', reply, name)
        self.assertIn("int prg32_save_host_stats(prg32_save_stats_t *stats)", SAVE_C)

    def test_counters_never_change_the_store(self):
        # Only g_stats is written by the counters; the store's own state is
        # copied into the reply, never set from it.
        body = function_body(SAVE_C, "int prg32_save_host_stats(")
        self.assertNotRegex(body, r"\bg_(active|generation|end|dirty|bank_size)\s*=")

    def test_routes_registered_listed_and_within_the_limit(self):
        for uri, method, handler in (("/api/saves", "HTTP_GET", "get_saves"),
                                     ("/api/saves/import", "HTTP_POST", "post_save_import")):
            self.assertRegex(HTTP, rf'\.uri = "{re.escape(uri)}",\s*\.method = {method},\s*\.handler = {handler}')
        index = function_body(HTTP, "static esp_err_t send_api_index(")
        for path, method in (("/api/saves", "GET"), ("/api/saves/import", "POST")):
            self.assertIn(f'{{\\"method\\":\\"{method}\\",\\"path\\":\\"{path}\\",\\"available\\":true}}', index)
        registered = HTTP.count("httpd_register_uri_handler(server, &")
        scores = (PRG32 / "prg32_http_scores.c").read_text().count("httpd_register_uri_handler(server, &")
        limit = int(re.search(r"cfg\.max_uri_handlers = (\d+);", HTTP).group(1))
        self.assertLessEqual(registered + scores, limit)

    def test_import_validates_before_storing(self):
        body = function_body(HTTP, "static esp_err_t post_save_import(")
        self.assertIn("PRG32_SAVE_HEADER_SIZE + PRG32_SAVE_MAX_SIZE", body)
        self.assertLess(body.index("total > PRG32_SAVE_HEADER_SIZE"), body.index("malloc"))
        self.assertIn("prg32_save_host_import(", body)
        self.assertIn("free(data)", body)


if __name__ == "__main__":
    unittest.main()
