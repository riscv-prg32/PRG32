"""Tests for save-wear, the save store's flash wear (Phase F increment 10), and
the store skipping writes equal to the stored save (increment 11).

`ModelStore` keeps one bank the way components/prg32/prg32_save.c does: a
write that does not fit compacts first (the live saves, the replaced one
included, are copied after the 32-byte bank header, and the generation
grows by one), then appends. Since increment 11 a save equal to the stored
one (schema, timestamp and payload) is counted as skipped and not appended.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO

from prg32.esp32c6.save_faults_esp32c6 import stored_size
from prg32.esp32c6.save_wear_esp32c6 import (BANK_HEADER_SIZE, TEST_APP, cycles_per_write, lifetime_erases,
                                             projection, run_wear, writes_per_compaction)
from prg32.save.prg32sav import MAX_SIZE, SaveContainer, pack, unpack


ROOT = Path(__file__).resolve().parents[1]


class ModelStore:
    def __init__(self, bank_size: int = 262144, generation: int = 182, early: int = 0,
                 skips: bool = True) -> None:
        self.skips = skips          # False: firmware before increment 11
        self.skipped = 0
        self.bank_size = bank_size
        self.generation = generation
        self.compactions = 0
        self.early = early          # compact this many bytes too soon (a broken store)
        self.saves: dict[tuple[str, int], bytes] = {("name:Pong", 1): pack(SaveContainer("name:Pong", 1, 2, b"abcd"))}
        self.end = BANK_HEADER_SIZE + self.live()
        self.change_other = False

    def live(self) -> int:
        return sum(stored_size(len(unpack(b).payload)) for b in self.saves.values())

    def list(self, app=None) -> dict:
        rows = [{"app": a, "slot": s, "size": len(unpack(b).payload), "schema": unpack(b).schema,
                 "sequence": unpack(b).sequence} for (a, s), b in sorted(self.saves.items())]
        return {"saves": rows, "used": self.live(),
                "store": {"bank_size": self.bank_size, "generation": self.generation,
                          "compactions": self.compactions, "compact_last_us": 1000,
                          **({"skipped": self.skipped} if self.skips else {})}}

    def import_save(self, container: bytes) -> dict:
        save = unpack(container)
        old = self.saves.get((save.app_id, save.slot))
        if self.skips and old is not None:
            kept = unpack(old)
            if (kept.schema, kept.timestamp, kept.payload) == (save.schema, save.timestamp, save.payload):
                self.skipped += 1
                return {"sequence": kept.sequence}
        need = stored_size(len(save.payload))
        if self.end + need > self.bank_size - self.early:
            self.end = BANK_HEADER_SIZE + self.live()
            self.generation += 1
            self.compactions += 1
        self.end += need
        self.saves[(save.app_id, save.slot)] = container
        if self.change_other:
            self.saves[("name:Pong", 1)] = pack(SaveContainer("name:Pong", 1, 3, b"abcd"))
        return {"sequence": 1}

    def export(self, app: str, slot: int) -> bytes:
        return self.saves[(app, slot)]

    def delete(self, app: str, slot: int) -> bool:
        return self.saves.pop((app, slot), None) is not None


def quiet_run(store, size=MAX_SIZE, writes=60, same=False):
    with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
        return run_wear(store, size, writes, [60.0, 1.0], 100_000, same)


class SaveWearTests(unittest.TestCase):
    def test_the_model_store_compacts_where_the_model_says(self):
        for size, writes in ((MAX_SIZE, 60), (64, 4000), (0, 5000)):
            store = ModelStore()
            record = quiet_run(store, size, writes)
            self.assertTrue(record["passed"], (size, record["errors"]))
            self.assertGreaterEqual(len(record["intervals"]), 1)
            self.assertEqual({record["expected_writes_per_compaction"]}, set(record["intervals"]))
            self.assertNotIn((TEST_APP, 0), store.saves)
            self.assertAlmostEqual(record["measured_cycles_per_write"], record["model_cycles_per_write"],
                                   delta=record["model_cycles_per_write"] * 0.5)

    def test_a_compaction_at_the_first_write_copies_no_test_save(self):
        # A nearly full bank compacts at the first write, before the test save
        # exists: the next interval holds one write more (found on the C6).
        store = ModelStore()
        store.end = store.bank_size - 100
        record = quiet_run(store, writes=60)
        self.assertTrue(record["passed"], record["errors"])
        self.assertEqual(1, record["writes"][0]["compacted"])
        self.assertEqual(record["expected_writes_per_compaction"] + 1, record["intervals"][0])
        self.assertEqual(record["intervals"], record["expected_intervals"])

    def test_a_store_compacting_early_fails(self):
        record = quiet_run(ModelStore(early=20000))
        self.assertFalse(record["passed"])
        self.assertIn("differ from the model", record["errors"][0])

    def test_another_save_changed_fails(self):
        store = ModelStore()
        store.change_other = True
        record = quiet_run(store, writes=5)
        self.assertIn("another application's saves changed", record["errors"])

    def test_refuses_a_board_holding_the_test_save(self):
        store = ModelStore()
        store.saves[(TEST_APP, 0)] = pack(SaveContainer(TEST_APP, 0, 1, b""))
        with self.assertRaises(SystemExit):
            quiet_run(store, writes=1)

    def test_too_few_writes_is_named(self):
        record = quiet_run(ModelStore(), writes=3)
        self.assertIn("too few", " ".join(record["errors"]))

    def test_lifetime_erases_alternate_between_banks(self):
        self.assertEqual((1, 0), lifetime_erases(1))
        self.assertEqual((1, 1), lifetime_erases(2))
        self.assertEqual((119, 119), lifetime_erases(238))
        self.assertEqual((92, 91), lifetime_erases(183))

    def test_projection_arithmetic(self):
        stored = stored_size(MAX_SIZE)
        live = stored + 232
        writes = writes_per_compaction(262144, live, stored)
        self.assertEqual((262144 - 32 - live) // stored, writes)
        self.assertAlmostEqual(1 / (2 * writes), cycles_per_write(262144, live, stored))
        row = projection(262144, live, stored, 60.0, 100_000)
        self.assertAlmostEqual(60 * 3600 / (2 * writes), row["cycles_per_hour"], places=2)
        self.assertAlmostEqual(100_000 / row["cycles_per_hour"], row["hours_to_endurance"], delta=0.1)


    def test_same_payload_is_skipped_and_never_compacts(self):
        record = quiet_run(ModelStore(), writes=200, same=True)
        self.assertTrue(record["passed"], record["errors"])
        self.assertEqual(199, record["skipped"])
        self.assertEqual(0, record["compactions"])

    def test_same_payload_on_a_store_that_rewrites_fails(self):
        record = quiet_run(ModelStore(skips=False), writes=40, same=True)
        self.assertFalse(record["passed"])
        self.assertIn("no skipped counter", " ".join(record["errors"]))


class SkipIdenticalWritesSourceTests(unittest.TestCase):
    """Where the firmware applies the rule and reports it."""

    def test_the_store_compares_before_quota_and_room(self):
        source = (ROOT / "components/prg32/prg32_save.c").read_text()
        # Imports (store_locked) and cartridge writes (cartridge_write_locked,
        # since increment 12) both compare first, then hand a changed save to
        # store_changed_locked, which applies the quota and the room.
        for name in ("static int store_locked(", "static int cartridge_write_locked("):
            body = source[source.index(name):]
            body = body[:body.index("\n}\n")]
            compare = body.index("same_as_stored(old, schema,")
            self.assertLess(compare, body.index("store_changed_locked("))
            self.assertIn("g_stats.skipped++", body[compare:body.index("store_changed_locked(")])
        changed = source[source.index("static int store_changed_locked("):]
        self.assertIn("PRG32_SAVE_APP_QUOTA", changed[:changed.index("\n}\n")])
        rule = source[source.index("static bool same_as_stored("):source.index("static int store_changed_locked(")]
        for check in ("old->deleted", "old->length != size", "h.schema != schema", "h.timestamp != timestamp",
                      "memcmp(g_chunk, data + done, n)"):
            self.assertIn(check, rule)
        # A read error counts as different: every failed read returns false.
        self.assertNotIn("return true;\n        }", rule)

    def test_the_counter_is_reported_by_both_links_and_the_cli(self):
        self.assertIn("uint32_t skipped;", (ROOT / "components/prg32/prg32_save_host.h").read_text())
        http = (ROOT / "components/prg32/prg32_http_games.c").read_text()
        self.assertRegex(http, r'\\"failures\\":%lu,\\"skipped\\":%lu[,}]')
        self.assertIn("(unsigned long)st.skipped", http)
        self.assertIn('cJSON_AddNumberToObject(store, "skipped", stats.skipped);',
                      (ROOT / "components/prg32/prg32_usb_protocol.c").read_text())
        from prg32.esp32c6.saves_esp32c6 import store_summary
        self.assertIn("3 writes equal to the stored save skipped", store_summary({"skipped": 3}))
        self.assertNotIn("skipped", store_summary({}))

    def test_the_golden_trace_is_recorded(self):
        self.assertIn('"save_skip.txt"', (ROOT / "tests/golden/golden.py").read_text())
        trace = (ROOT / "tests/golden/expected/save_skip.txt").read_text()
        self.assertIn("200 writes of the same 16 KiB to slot 5, 0 refused", trace)
        self.assertRegex(trace, r"after them +-> 0 \| appends \d+ skipped \d+ compactions 0")


if __name__ == "__main__":
    unittest.main()
