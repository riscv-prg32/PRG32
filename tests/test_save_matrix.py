"""Tests for save-matrix, every directed save transfer (Phase F increment 9).

The targets here are in-memory consoles that store an imported container as
the firmware does (docs/software/save_abi.md, "Export and import"): the
console gives it its own next sequence number and the CRC that covers it.
"""

from __future__ import annotations

import argparse
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO

from prg32.save.matrix import (APP_QUOTA, PAYLOAD_SIZES, TEST_APP, Target, compare, parse_target,
                               quota_bytes, run_matrix, test_save)
from prg32.save.prg32sav import MAX_SIZE, SLOT_COUNT, SaveContainer, pack, unpack


class FakeConsole:
    """The save transport calls of one console, kept in a dictionary."""

    def __init__(self, sequence: int = 10, others: dict | None = None) -> None:
        self.sequence = sequence
        self.stored: dict[tuple[str, int], bytes] = dict(others or {})
        self.corrupt_export = False
        self.delete_also: tuple[str, int] | None = None

    def list(self, app=None) -> dict:
        saves = []
        for (name, slot), blob in sorted(self.stored.items()):
            save = unpack(blob)
            saves.append({"app": name, "slot": slot, "size": len(save.payload),
                          "schema": save.schema, "sequence": save.sequence})
        return {"saves": [s for s in saves if app is None or s["app"] == app]}

    def import_save(self, container: bytes) -> dict:
        save = unpack(container)
        self.sequence += 1
        stored = SaveContainer(save.app_id, save.slot, save.schema, save.payload, self.sequence,
                               save.timestamp)
        self.stored[(save.app_id, save.slot)] = pack(stored)
        return {"app": save.app_id, "slot": save.slot, "size": len(save.payload),
                "sequence": self.sequence}

    def export(self, app: str, slot: int) -> bytes:
        blob = self.stored[(app, slot)]
        if self.corrupt_export:
            save = unpack(blob)
            blob = pack(SaveContainer(save.app_id, save.slot, save.schema + 1, save.payload,
                                      save.sequence, save.timestamp))
        return blob

    def delete(self, app: str, slot: int) -> bool:
        if self.delete_also and self.delete_also in self.stored:
            del self.stored[self.delete_also]
        return self.stored.pop((app, slot), None) is not None

    def close(self) -> None:
        pass


def other_save(app: str = "name:Pong", slot: int = 2) -> dict:
    return {(app, slot): pack(SaveContainer(app, slot, 3, b"\x01\x02\x03", 7, 0))}


def targets(*consoles: FakeConsole) -> list[Target]:
    return [Target(name, "fake", console) for name, console in zip(("qemu", "c6", "p4", "qt"), consoles)]


class SaveMatrixTests(unittest.TestCase):
    def run_quietly(self, items):
        with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
            return run_matrix(items)

    def test_every_directed_pair_is_copied_and_checked(self):
        consoles = [FakeConsole(10), FakeConsole(200, other_save()), FakeConsole(5)]
        record = self.run_quietly(targets(*consoles))
        self.assertTrue(record["passed"], record["errors"])
        seeds = [s for s in record["steps"] if s["kind"] == "seed"]
        copies = [(s["source"], s["dest"]) for s in record["steps"] if s["kind"] == "copy"]
        self.assertEqual(3, len(seeds))
        self.assertEqual({("qemu", "c6"), ("qemu", "p4"), ("c6", "qemu"), ("c6", "p4"),
                          ("p4", "qemu"), ("p4", "c6")}, set(copies))
        # The test saves are gone and the other application's save is kept.
        self.assertEqual({}, consoles[0].stored)
        self.assertEqual(other_save(), consoles[1].stored)
        self.assertTrue(all(row["unchanged"] for row in record["isolation"]))

    def test_a_changed_field_fails_the_step(self):
        consoles = [FakeConsole(), FakeConsole()]
        consoles[1].corrupt_export = True
        record = self.run_quietly(targets(*consoles))
        self.assertFalse(record["passed"])
        failed = [s for s in record["steps"] if s["differences"]]
        self.assertTrue(all(s["dest"] == "c6" for s in failed))
        self.assertIn("schema", failed[0]["differences"][0])

    def test_another_applications_save_must_stay(self):
        consoles = [FakeConsole(), FakeConsole(others=other_save())]
        consoles[1].delete_also = ("name:Pong", 2)
        record = self.run_quietly(targets(*consoles))
        self.assertFalse(record["passed"])
        self.assertIn("other applications' saves changed", " ".join(record["errors"]))

    def test_refuses_a_target_that_already_holds_test_saves(self):
        console = FakeConsole(others={(TEST_APP, 0): test_save(0)})
        with self.assertRaises(SystemExit):
            self.run_quietly(targets(console, FakeConsole()))
        self.assertIn((TEST_APP, 0), console.stored)

    def test_compare_ignores_only_the_sequence_and_the_crc(self):
        sent = test_save(2)
        save = unpack(sent)
        renumbered = pack(SaveContainer(save.app_id, save.slot, save.schema, save.payload, 99, save.timestamp))
        self.assertNotEqual(sent, renumbered)
        self.assertEqual([], compare(sent, renumbered))
        other_time = pack(SaveContainer(save.app_id, save.slot, save.schema, save.payload, 99, 1))
        self.assertIn("timestamp", compare(sent, other_time)[0])
        self.assertIn("not a valid save", compare(sent, sent[:-1])[0])

    def test_test_saves_cover_the_largest_and_an_empty_payload(self):
        self.assertEqual(MAX_SIZE, len(unpack(test_save(0)).payload))
        self.assertEqual(0, len(unpack(test_save(1)).payload))
        self.assertEqual(SLOT_COUNT, len(PAYLOAD_SIZES))
        payloads = {unpack(test_save(i)).payload[:12] for i in range(2, SLOT_COUNT)}
        self.assertEqual(SLOT_COUNT - 2, len(payloads))
        self.assertLessEqual(quota_bytes(SLOT_COUNT), APP_QUOTA)

    def test_target_argument(self):
        target = parse_target("p4=/dev/cu.usbmodem1")
        self.assertEqual(("p4", "/dev/cu.usbmodem1"), (target.name, target.endpoint))
        self.assertEqual("http://h", parse_target("c6=http://h").endpoint)
        for bad in ("p4", "=x", "p 4=x", "p4="):
            with self.assertRaises(argparse.ArgumentTypeError):
                parse_target(bad)


if __name__ == "__main__":
    unittest.main()
