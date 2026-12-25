"""Cartridge web requests (ABI 1.21, components/prg32/prg32_web.c)."""

from __future__ import annotations

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMPONENT = ROOT / "components/prg32"


class WebRequestTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("cc"), "no host C compiler")
    def test_requests_on_the_host(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "web_test"
            subprocess.run([
                "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-DPRG32_STORE_URL_MAX_LEN=128", "-fsanitize=address,undefined",
                "-Itests/web/stubs", "-Itests/golden/stubs", "-Icomponents/prg32",
                "-Icomponents/prg32/include", "-Icomponents/prg32_audio/include",
                "tests/web/web_test.c", "components/prg32/prg32_web.c", "-o", str(binary),
            ], cwd=ROOT, check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_request_ends_with_its_cartridge(self) -> None:
        cart = (COMPONENT / "prg32_cart.c").read_text(encoding="utf-8")
        self.assertEqual(cart.count("prg32_web_cancel();"), 2)
        self.assertEqual(cart.count("prg32_sd_files_close_all();"), 2)


if __name__ == "__main__":
    unittest.main()
