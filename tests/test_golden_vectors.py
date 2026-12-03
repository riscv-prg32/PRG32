"""Phase A golden vectors: audio PCM, framebuffers, input and storage traces.

tests/golden/golden.py compiles real firmware sources on the host and hashes
their deterministic outputs. A mismatch means a behaviour change in the audio
engine, the renderers and display backends, the input path, the cartridge
runtime and its storage calls, or the AUD0 packer. See docs/roadmap/README.md
for how to update the vectors.
"""

from __future__ import annotations

import importlib.util
import shutil
import unittest
from pathlib import Path

GOLDEN = Path(__file__).resolve().parent / "golden" / "golden.py"


def load_golden():
    spec = importlib.util.spec_from_file_location("prg32_golden", GOLDEN)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


class GoldenVectorTests(unittest.TestCase):
    def test_outputs_match_the_recorded_vectors(self) -> None:
        if shutil.which("cc") is None:
            raise unittest.SkipTest("a host C compiler is required")
        golden = load_golden()
        actual, texts = golden.compute()
        problems = golden.compare(actual)
        self.assertEqual(problems, [], "\n".join(problems))
        for name, text in texts.items():
            expected = (golden.EXPECTED_DIR / name).read_text(encoding="utf-8")
            self.assertEqual(text, expected, name)


if __name__ == "__main__":
    unittest.main()
