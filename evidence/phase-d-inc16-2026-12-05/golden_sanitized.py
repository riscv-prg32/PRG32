"""Phase D increment 16: the golden harnesses under AddressSanitizer and
UndefinedBehaviorSanitizer (-fno-sanitize-recover=all), with the PCM of every
audio vector now rendered through components/prg32_audio/audio_selftest.c, the
file the firmware's audio self-test builds. Every output, in the 8-voice and
the 32-voice build, must equal its recorded vector.

Usage (repository root): python3 evidence/phase-d-inc16-2026-12-05/golden_sanitized.py
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "golden"))

import golden  # noqa: E402

golden.CFLAGS = [*golden.CFLAGS, "-g", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
actual, _ = golden.compute()
problems = golden.compare(actual)
for problem in problems:
    print(problem)
print(f"{len(actual)} outputs under ASan + UBSan, {len(problems)} mismatches")
sys.exit(1 if problems else 0)
