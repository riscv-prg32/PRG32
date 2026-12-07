"""Tests for the minimum time between a cartridge's changed save writes (Phase F increment 12).

The behaviour itself is in the golden trace tests/golden/expected/save_interval.txt
(the store compiled for the host, with a controlled clock). These tests keep
the contract where cartridges and hosts read it: the error and the interval in
prg32.h, the feature bit in the ABI table and the generator, where the store
applies the limit, and the `busy` counter on both links and in `save-list`.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

from prg32.abi import abi_generated
from prg32.esp32c6.saves_esp32c6 import store_summary

ROOT = Path(__file__).resolve().parents[1]
PRG32 = ROOT / "components/prg32"


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start)]


class SaveIntervalContractTests(unittest.TestCase):
    def test_error_and_interval_in_the_public_header(self):
        header = (PRG32 / "include/prg32.h").read_text()
        self.assertIn("#define PRG32_SAVE_ERR_BUSY (-8)", header)
        self.assertIn("#define PRG32_SAVE_MIN_INTERVAL_MS 1000u", header)
        # The older errors keep their values.
        for name, value in (("INVALID", -1), ("NOT_FOUND", -2), ("TOO_SMALL", -3), ("QUOTA", -4),
                            ("FULL", -5), ("IO", -6), ("UNAVAILABLE", -7)):
            self.assertIn(f"#define PRG32_SAVE_ERR_{name} ({value})", header)

    def test_feature_bit_without_a_new_abi_version(self):
        abi_h = (PRG32 / "include/prg32_abi.h").read_text()
        self.assertIn("#define PRG32_FEATURE_SAVE_MIN_INTERVAL (1u << 21)", abi_h)
        self.assertIn("PRG32_FEATURE_SAVE_MIN_INTERVAL", (PRG32 / "prg32_abi_table.c").read_text())
        self.assertEqual(1 << 21, abi_generated.FEATURE_BITS["save_min_interval"])
        # A bit without table entries: it came with ABI 1.16 and added no
        # version of its own (ABI 1.17 appended prg32_debug, an entry).
        self.assertEqual(1, abi_generated.ABI_MAJOR)
        self.assertGreaterEqual(abi_generated.ABI_MINOR, 16)

    def test_the_limit_applies_to_changed_cartridge_writes_only(self):
        source = (PRG32 / "prg32_save.c").read_text()
        cartridge = function_body(source, "static int cartridge_write_locked(")
        same = cartridge.index("same_as_stored(")
        busy = cartridge.index("return PRG32_SAVE_ERR_BUSY;")
        store = cartridge.index("store_changed_locked(")
        self.assertLess(same, busy)       # an equal write is never refused
        self.assertLess(busy, store)      # refused before any flash work
        self.assertIn("now - old->written_ms < g_min_interval_ms", cartridge)
        self.assertIn("e->written_ms = now;", cartridge[store:])
        self.assertIn("cartridge_write_locked(", function_body(source, "int prg32_save_write("))
        # Imports and deletes are not limited.
        self.assertNotIn("PRG32_SAVE_ERR_BUSY", function_body(source, "static int store_locked("))
        self.assertNotIn("PRG32_SAVE_ERR_BUSY", function_body(source, "int prg32_save_delete("))
        self.assertNotIn("written_ms", function_body(source, "int prg32_save_host_import("))
        # A new index entry starts with no write time.
        index = function_body(source, "static int index_container(")
        self.assertIn("memset(e, 0, sizeof(*e));", index)

    def test_busy_counter_on_both_links_and_in_save_list(self):
        self.assertIn("uint32_t busy;", (PRG32 / "prg32_save_host.h").read_text())
        http = (PRG32 / "prg32_http_games.c").read_text()
        self.assertRegex(http, r'\\"skipped\\":%lu,\\"busy\\":%lu[,}]')
        self.assertIn("(unsigned long)st.busy", http)
        self.assertIn('cJSON_AddNumberToObject(store, "busy", stats.busy);',
                      (PRG32 / "prg32_usb_protocol.c").read_text())
        self.assertIn("2 refused as too soon (PRG32_SAVE_ERR_BUSY)", store_summary({"busy": 2}))
        self.assertNotIn("refused", store_summary({}))

    def test_http_saves_header_fits_its_buffer(self):
        http = (PRG32 / "prg32_http_games.c").read_text()
        start = http.index("char line[768];")
        call = http[http.index("snprintf(line, sizeof(line),", start):http.index("(unsigned long)usage.count", start)]
        fmt = "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', call)).replace('\\"', '"')
        widest = fmt.replace("%lu", "4294967295").replace("%u", "4294967295").replace("%s", "false")
        self.assertLess(len(widest) + 1, 768)

    def test_golden_trace_recorded(self):
        self.assertIn('"save_interval.txt"', (ROOT / "tests/golden/golden.py").read_text())
        trace = (ROOT / "tests/golden/expected/save_interval.txt").read_text()
        self.assertIn("limit 1000 ms", trace)
        self.assertRegex(trace, r"16 ms later, pattern 2 +-> -8 ")
        self.assertRegex(trace, r"1000 ms after the write, pattern 2 +-> 0 ")
        self.assertRegex(trace, r"1 ms later, pattern 2 again +-> 0 \| appends \d+ skipped 1 ")
        self.assertRegex(trace, r"1000 ms later, across the wrap +-> 0 ")


if __name__ == "__main__":
    unittest.main()
