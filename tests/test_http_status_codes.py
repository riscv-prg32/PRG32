"""Firmware HTTP refusals must carry their real status code.

ESP-IDF's ``httpd_resp_send_err()`` takes an ``httpd_err_code_t`` such as
``HTTPD_400_BAD_REQUEST``. A bare number like ``400`` is not one of its enum
values, so the server answers it with status 500 whatever the cause. Before
2026-12-05 every refusal of the board's HTTP API except ``POST /api/key``
reached hosts as 500 for that reason. See docs/software/api.md#common-conventions.
"""
from __future__ import annotations

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]

# The first argument, then a status written as a number (possibly cast or
# wrapped in parentheses), across line breaks.
BARE_STATUS = re.compile(r"httpd_resp_send_err\s*\(\s*[^,()]+,\s*[(\s]*(?:\([^)]*\)\s*)?\d")
ENUM_STATUS = re.compile(r"httpd_resp_send_err\s*\(\s*[^,()]+,\s*(HTTPD_[0-9A-Z_]+)\s*,")


def firmware_sources() -> list[Path]:
    return sorted(p for folder in ("components", "main")
                  for p in (ROOT / folder).rglob("*.c")
                  if "managed_components" not in p.parts)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


class HttpStatusCodeTests(unittest.TestCase):
    def test_no_bare_number_status(self) -> None:
        found = []
        for path in firmware_sources():
            text = strip_comments(path.read_text(encoding="utf-8"))
            for match in BARE_STATUS.finditer(text):
                line = text.count("\n", 0, match.start()) + 1
                found.append(f"{path.relative_to(ROOT)}:{line}: {match.group(0)}")
        self.assertEqual(found, [], "pass an HTTPD_* httpd_err_code_t, not a number")

    def test_detector_catches_bare_numbers(self) -> None:
        for bad in ('httpd_resp_send_err(req, 400, "x");',
                    'httpd_resp_send_err(r,\n    403, msg);',
                    'httpd_resp_send_err(req, (httpd_err_code_t)500, "x");'):
            self.assertRegex(bad, BARE_STATUS)
        self.assertNotRegex('httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "x");', BARE_STATUS)

    def test_http_handlers_use_known_codes(self) -> None:
        # The codes ESP-IDF defines in esp_http_server.h that the handlers use.
        known = {"HTTPD_400_BAD_REQUEST", "HTTPD_403_FORBIDDEN", "HTTPD_404_NOT_FOUND",
                 "HTTPD_405_METHOD_NOT_ALLOWED", "HTTPD_408_REQ_TIMEOUT",
                 "HTTPD_500_INTERNAL_SERVER_ERROR"}
        used = set()
        for name in ("prg32_http_games.c", "prg32_http_scores.c"):
            text = (ROOT / "components" / "prg32" / name).read_text(encoding="utf-8")
            codes = ENUM_STATUS.findall(text)
            self.assertTrue(codes, name)
            used.update(codes)
        self.assertLessEqual(used, known)
        self.assertIn("HTTPD_400_BAD_REQUEST", used)
        self.assertIn("HTTPD_403_FORBIDDEN", used)


if __name__ == "__main__":
    unittest.main()
