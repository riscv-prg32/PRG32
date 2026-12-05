"""Phase D increment 14: the golden harnesses under AddressSanitizer and
UndefinedBehaviorSanitizer (-fno-sanitize-recover=all). Every output, the
voice-handle, sample-lifetime and MOD order-table checks (audio_handles.txt)
and the handle PCM included, in the 8-voice and the 32-voice build, must equal
its recorded vector. (Without the order-table check of increment 14 the
harness itself stops: the overwritten module keeps playing. ASan does not
report that read, which lands in other valid memory far past the module.)

Usage (repository root): python3 evidence/phase-d-inc14-2026-12-05/golden_sanitized.py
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
