"""PSRAM on the ESP32-P4 (2026-12-13, docs/hardware/memory.md#psram-on-the-esp32-p4).

Source and configuration checks, no board: the P4 profile turns PSRAM on as a
heap of its own (MALLOC_CAP_SPIRAM only), the other targets do not, every
free-heap figure stays on internal SRAM, and HELLO and /api/runtime report
the PSRAM.
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROFILES = ROOT / "profiles"
FIRMWARE = ROOT / "components" / "prg32"


def settings(name: str) -> dict[str, str]:
    """CONFIG_ lines of a defaults file: value, or "n" for "is not set"."""
    values = {}
    for line in (PROFILES / name).read_text(encoding="utf-8").splitlines():
        unset = re.match(r"#\s*(CONFIG_\w+) is not set", line)
        if unset:
            values[unset.group(1)] = "n"
        elif line.startswith("CONFIG_"):
            key, _, value = line.partition("=")
            values[key] = value
    return values


class ProfileTests(unittest.TestCase):
    def test_the_p4_profile_turns_psram_on_as_a_separate_heap(self):
        p4 = settings("sdkconfig.defaults.esp32p4")
        self.assertEqual(p4.get("CONFIG_SPIRAM"), "y")
        self.assertEqual(p4.get("CONFIG_SPIRAM_USE_CAPS_ALLOC"), "y")
        self.assertEqual(p4.get("CONFIG_SPIRAM_USE_MALLOC"), "n")
        # A P4 board without PSRAM must still boot.
        self.assertEqual(p4.get("CONFIG_SPIRAM_IGNORE_NOTFOUND"), "y")
        # HTTPS runs out of DMA memory when either of these stays in SRAM
        # (docs/hardware/memory.md#store-connections).
        self.assertEqual(p4.get("CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC"), "y")
        self.assertEqual(p4.get("CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM"), "y")

    def test_no_other_profile_turns_psram_on(self):
        for path in sorted(PROFILES.glob("sdkconfig.*")):
            if path.name == "sdkconfig.defaults.esp32p4":
                continue
            with self.subTest(profile=path.name):
                self.assertNotEqual(settings(path.name).get("CONFIG_SPIRAM"), "y")


class FirmwareTests(unittest.TestCase):
    def source(self, name: str) -> str:
        return (FIRMWARE / name).read_text(encoding="utf-8")

    def firmware_sources(self):
        roots = [FIRMWARE, ROOT / "components" / "prg32_audio", ROOT / "main"]
        return sorted(path for root in roots for path in root.glob("*.c"))

    def test_heap_figures_leave_the_psram_out(self):
        # The PSRAM heap has MALLOC_CAP_DEFAULT and MALLOC_CAP_8BIT: the IDF
        # totals and a bare 8BIT query would count its 32 MB.
        forbidden = re.compile(
            r"esp_get_free_heap_size\(|esp_get_minimum_free_heap_size\("
            r"|heap_caps_get_(free_size|largest_free_block|minimum_free_size)"
            r"\(\s*MALLOC_CAP_8BIT\s*\)")
        for path in self.firmware_sources():
            with self.subTest(file=str(path.relative_to(ROOT))):
                self.assertIsNone(forbidden.search(path.read_text(encoding="utf-8")))

    def test_the_heap_helpers_count_internal_sram_with_psram_only(self):
        header = (ROOT / "components/prg32_audio/include/prg32_heap.h").read_text(encoding="utf-8")
        caps = header[header.index("static inline uint32_t prg32_heap_caps("):]
        caps = caps[: caps.index("\n}\n")]
        self.assertIn("CONFIG_SPIRAM", caps)
        self.assertIn("caps | MALLOC_CAP_INTERNAL", caps)
        self.assertIn("return caps;", caps)  # unchanged without PSRAM
        self.assertIn("heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_DEFAULT))", header)
        self.assertIn("heap_caps_get_minimum_free_size(prg32_heap_caps(MALLOC_CAP_DEFAULT))", header)

    def test_the_port_helpers_follow_the_build(self):
        port = self.source("prg32_port.c")
        for helper in ("prg32_port_psram_size", "prg32_port_psram_free",
                       "prg32_port_malloc_large"):
            body = port[port.index(f"{helper}("):]
            body = body[: body.index("\n}\n")]
            with self.subTest(helper=helper):
                self.assertIn("CONFIG_SPIRAM", body)
        large = port[port.index("void *prg32_port_malloc_large("):]
        large = large[: large.index("\n}\n")]
        self.assertIn("MALLOC_CAP_SPIRAM", large)
        self.assertIn("return malloc(size);", large)  # falls back to internal SRAM

    def test_large_transfer_buffers_use_the_helper(self):
        expected = {
            "prg32_usb_protocol.c": ["g_save_import.buffer = prg32_port_malloc_large(",
                                     "payload = prg32_port_malloc_large(header.payload_size)"],
            "prg32_http_games.c": ["uint8_t *data = prg32_port_malloc_large(total);"],
            "prg32_setup_store.c": ["char *window = prg32_port_malloc_large(PRG32_STORE_WINDOW_BYTES);"],
        }
        for name, snippets in expected.items():
            text = self.source(name)
            for snippet in snippets:
                with self.subTest(file=name, snippet=snippet):
                    self.assertIn(snippet, text)

    def test_hello_and_runtime_report_the_psram(self):
        for name in ("prg32_usb_protocol.c", "prg32_http_games.c"):
            text = self.source(name)
            with self.subTest(file=name):
                self.assertIn('\\"psram_size\\":%lu', text)
                self.assertIn('\\"psram_free\\":%lu', text)
                self.assertIn("prg32_port_psram_size()", text)
                self.assertIn("prg32_port_psram_free()", text)


if __name__ == "__main__":
    unittest.main()
