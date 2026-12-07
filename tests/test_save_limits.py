"""Tests for `save-limits` and deleting from a full store (Phase F increment 15).

`save-limits` (prg32/save/limits.py) is run here against a model of the
firmware's store: its header checks and refusal texts, the 64 KiB quota of
stored bytes, one bank of 262,112 bytes, at most 64 saves, and (since this
increment) a delete that works when the store has no room for a deletion
record. Each fault the tool must find is put into the model alone. The
firmware side is checked in the source: both delete paths go through
delete_live_locked(), and `full_deletes` is reported on both links; the
golden trace save_full.txt runs the store itself.
"""

from __future__ import annotations

import struct
import sys
import unittest
import zlib
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from prg32.save import limits  # noqa: E402
from prg32.save.prg32sav import CRC_START, HEADER, HEADER_SIZE, MAGIC, MAX_SIZE  # noqa: E402

PRG32 = ROOT / "components/prg32"
CAPACITY = 262_112   # a 256 KiB bank less its 32-byte header
QUOTA = 65_536


class ModelStore:
    """The firmware store's rules, as the device protocol reports them."""

    def __init__(self, fixed=True, others=None, flash_on_refusal=False, change_other=False,
                 quota_off_by=0):
        self.saves: dict[tuple[str, int], dict] = {}
        self.store = {"bank": 0, "generation": 1, "bank_size": 262_144, "bank_end": 32, "appends": 0,
                      "compactions": 0, "failures": 0, "skipped": 0, "busy": 0}
        if fixed:
            self.store["full_deletes"] = 0
        self.fixed = fixed
        self.flash_on_refusal = flash_on_refusal
        self.change_other = change_other
        self.quota = QUOTA + quota_off_by
        self.sequence = 1
        for app, slot, size in others or []:
            self._put(app, slot, size, 1)

    def _used(self, app=None):
        return sum(limits.stored_size(s["size"]) for (a, _), s in self.saves.items() if app in (None, a))

    def _put(self, app, slot, size, schema):
        self.saves[(app, slot)] = {"app": app, "slot": slot, "size": size, "schema": schema,
                                   "sequence": self.sequence}
        self.sequence += 1
        self.store["appends"] += 1
        self.store["bank_end"] += limits.stored_size(size)

    def _refuse(self, reason):
        if self.flash_on_refusal:
            self.store["appends"] += 1
        raise SystemExit(reason)

    # -- the transport --

    def list(self, app=None):
        saves = [dict(s) for (a, _), s in sorted(self.saves.items()) if app in (None, a)]
        return {"count": len(self.saves), "capacity": CAPACITY, "used": self._used(), "slots": 9,
                "max_size": MAX_SIZE, "app_quota": QUOTA, "store": dict(self.store), "saves": saves}

    def import_save(self, data, check=True):
        if len(data) < HEADER_SIZE:
            self._refuse("first save chunk must hold the 112-byte header")
        (magic, version, header_size, length, crc, flags, slot, schema, _seq, _ts, reserved,
         app_id) = HEADER.unpack_from(data, 0)
        if magic != MAGIC:
            self._refuse("not a .prg32sav container")
        if version != 1 or header_size != HEADER_SIZE:
            self._refuse("unsupported save container version")
        if length > MAX_SIZE:
            self._refuse("save is larger than 16 KiB")
        if slot >= 9:
            self._refuse("save slot out of range")
        if flags:
            self._refuse("save flags are not zero")
        if any(reserved):
            self._refuse("reserved bytes are not zero")
        name, _, rest = app_id.partition(b"\0")
        if not name or any(not 32 <= b < 127 for b in name) or any(rest):
            self._refuse("invalid application identity")
        if len(data) != HEADER_SIZE + length:
            self._refuse("out-of-order save chunk")
        if zlib.crc32(data[CRC_START:]) != crc:
            self._refuse("save CRC mismatch")
        app = name.decode()
        old = self.saves.get((app, slot))
        old_stored = limits.stored_size(old["size"]) if old else 0
        need = limits.stored_size(length)
        if self._used(app) - old_stored + need > self.quota:
            self._refuse("save quota exceeded")
        if self._used() + need > CAPACITY or (old is None and len(self.saves) >= 64):
            self._refuse("save storage full")
        self._put(app, slot, length, schema)
        if self.change_other:
            for (a, _), s in self.saves.items():
                if not a.startswith(limits.TEST_PREFIX):
                    s["sequence"] += 1000
        return {"app": app, "slot": slot}

    def delete(self, app, slot):
        if (app, slot) not in self.saves:
            return False
        if CAPACITY - self._used() < limits.stored_size(0):
            if not self.fixed:
                raise SystemExit("save storage full")
            self.store["full_deletes"] += 1
            self.store["compactions"] += 1
        del self.saves[(app, slot)]
        return True

    def runtime(self):
        return {}

    def close(self):
        pass


def run(store) -> dict:
    with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
        return limits.run_limits(store, log=lambda *_: None)


def failed(record) -> list[str]:
    return [f"[{c['step']}] {c['name']}" for c in record["failed"]]


class ToolTests(unittest.TestCase):
    OTHERS = [("name:Pong", 0, 100), ("org.example.game", 3, 4000)]

    def test_a_healthy_store_passes(self):
        store = ModelStore(others=self.OTHERS)
        record = run(store)
        self.assertEqual([], failed(record))
        names = {(c["step"], c["name"]) for c in record["checks"]}
        self.assertIn(("full", "no byte free"), names)
        self.assertIn(("count", "64 saves on the console"), names)
        self.assertEqual(13, sum(c["step"] == "malformed" for c in record["checks"]))
        # Twice in the full step, and the cleanup's first delete after it.
        self.assertEqual(3, store.store["full_deletes"])
        self.assertEqual({("name:Pong", 0), ("org.example.game", 3)}, set(store.saves))

    def test_every_malformed_case_is_malformed(self):
        for name, data, reasons in limits.malformed_cases():
            with self.subTest(name), self.assertRaises(SystemExit) as caught:
                ModelStore().import_save(data, check=False)
            self.assertTrue(any(r in str(caught.exception) for r in reasons), (name, str(caught.exception)))

    def test_a_store_that_cannot_delete_when_full_fails(self):
        store = ModelStore()
        store.store["full_deletes"] = 0      # claims the counter, but refuses
        store.fixed = False
        record = run(store)
        self.assertIn("[full] delete org.prg32.savelimits.fill0 slot 0 from the full store (1)", failed(record))

    def test_old_firmware_skips_the_full_store(self):
        record = run(ModelStore(fixed=False))
        self.assertEqual([], failed(record))
        self.assertTrue(any(c["name"].startswith("skipped: this firmware cannot delete") for c in record["checks"]))
        self.assertFalse(record["full_deletes_counter"])

    def test_flash_work_on_a_refusal_fails(self):
        record = run(ModelStore(flash_on_refusal=True))
        self.assertIn("[malformed] magic", failed(record))
        self.assertIn("[quota] a fourth 16 KiB save", failed(record))

    def test_a_wrong_quota_fails(self):
        # A quota a save larger takes the fourth save; one 4 bytes smaller
        # refuses the save that reaches it to the byte.
        self.assertIn("[quota] a fourth 16 KiB save", failed(run(ModelStore(quota_off_by=16_496))))
        self.assertIn("[quota] 15936 bytes, the quota to the byte", failed(run(ModelStore(quota_off_by=-4))))

    def test_another_save_changed_fails(self):
        self.assertIn("[end] every other save unchanged", failed(run(ModelStore(others=self.OTHERS,
                                                                                change_other=True))))

    def test_test_saves_already_there_stop_it(self):
        store = ModelStore(others=[(limits.TEST_PREFIX + "quota", 0, 10)])
        with self.assertRaises(SystemExit) as caught:
            run(store)
        self.assertIn("delete them first", str(caught.exception))

    def test_a_crowded_store_skips_the_count(self):
        # 60 saves of 4 KiB: four more 0-byte saves fit, so the count runs;
        # with 16 KiB saves the bank is full first and the count step skips.
        many = [(f"app.{n}", n % 9, 4000) for n in range(9)]
        self.assertEqual([], failed(run(ModelStore(others=many))))

    def test_stored_size_matches_the_firmware(self):
        source = (PRG32 / "prg32_save.c").read_text()
        self.assertIn("return ((uint32_t)sizeof(save_header_t) + length + 3u) & ~3u;", source)
        self.assertEqual(112, limits.stored_size(0))
        self.assertEqual(16_496, limits.stored_size(MAX_SIZE))
        self.assertEqual(116, limits.stored_size(1))


class FirmwareTests(unittest.TestCase):
    def test_both_deletes_use_the_full_store_path(self):
        source = (PRG32 / "prg32_save.c").read_text()
        body = source[source.index("static int delete_live_locked("):]
        body = body[:body.index("\n}\n")]
        self.assertIn("if (rc != PRG32_SAVE_ERR_FULL) {", body)
        self.assertIn("old->deleted = true;", body)
        self.assertIn("old->deleted = false;", body)   # put back when the compaction fails
        self.assertIn("g_stats.full_deletes++;", body)
        self.assertEqual(2, source.count("delete_live_locked(app_id, app_hash, slot, old);"))
        # No delete path writes a deletion record by itself any more.
        self.assertEqual(1, source.count("SAVE_FLAG_DELETED, NULL, 0);"))

    def test_the_compaction_fails_only_before_its_header(self):
        source = (PRG32 / "prg32_save.c").read_text()
        body = source[source.index("static int compact_locked(void) {"):]
        body = body[:body.index("\n}\n")]
        after_header = body[body.index("write_bank_header(target"):]
        after_header = after_header[after_header.index("return -1;") + 1:]
        self.assertNotIn("return -1", after_header)

    def test_reported_on_both_links_and_in_save_list(self):
        self.assertIn("uint32_t full_deletes;", (PRG32 / "prg32_save_host.h").read_text())
        self.assertIn('cJSON_AddNumberToObject(store, "full_deletes", stats.full_deletes);',
                      (PRG32 / "prg32_usb_protocol.c").read_text())
        http = (PRG32 / "prg32_http_games.c").read_text()
        self.assertIn('\\"full_deletes\\":%lu}', http)
        self.assertIn("(unsigned long)st.full_deletes);", http)
        from prg32.esp32c6.saves_esp32c6 import store_summary
        self.assertIn("2 deleted from a full store by a compaction", store_summary({"full_deletes": 2}))
        self.assertNotIn("full store", store_summary({"full_deletes": 0}))

    def test_the_golden_trace_records_it(self):
        golden = (ROOT / "tests/golden/golden.py").read_text()
        self.assertIn('"save_full.txt",', golden)
        harness = (ROOT / "tests/golden/harness_save.c").read_text()
        self.assertIn("static void scenario_full(void)", harness)
        self.assertIn("g_budget = cut;", harness[harness.index("static void scenario_full(void)"):])

    def test_registered_on_every_target(self):
        source = (ROOT / "prg32/prg32.py").read_text()
        for sub in ("esp32c6_sub", "esp32p4_sub", "qemu_sub"):
            self.assertIn(f"add_save_limits_command({sub},", source)

if __name__ == "__main__":
    unittest.main()
