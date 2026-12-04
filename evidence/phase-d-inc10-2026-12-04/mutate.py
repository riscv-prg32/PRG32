"""Mutation check of the long-sample change (Phase D increment 10, finding 10).

Each mutation undoes one part of the change in a copy of
components/prg32_audio, builds the golden audio harness against the copy, and
runs it. A mutation is caught when the harness stops on a check (exit 4) or its
long-sample or MOD outputs differ from the recorded golden vectors. The first
is the mixer and voice struct of increment 9 (git show d3420cc:), 32-bit
positions, under the new MOD parser. The repository's own files are never
changed.

Usage (from the repository root): python3 evidence/phase-d-inc10-2026-12-04/mutate.py
"""
from __future__ import annotations

import hashlib
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AUDIO = ROOT / "components" / "prg32_audio"
GOLDEN = ROOT / "tests" / "golden"
SOURCES = ["audio_mixer.c", "audio_mod.c", "audio_schedule.c", "audio_synth.c",
           "audio_assets.c", "audio_tracker.c"]
OUTPUTS = ["audio_long.txt", "audio_mod.txt", "audio_mod_mono.pcm", "audio_mod_stereo.pcm"]
BEFORE = "d3420cc"  # increment 9, the engine before this change

# (what the mutation breaks, file, original text, mutated text)
MUTATIONS = [
    ("voice positions back to 32 bits", "audio_internal.h",
     "    uint64_t position_fp;\n", "    uint32_t position_fp;\n"),
    ("loop end computed in 32 bits", "audio_mixer.c",
     "uint64_t loop_end_fp = (uint64_t)voice->loop_end << PRG32_AUDIO_FP_SHIFT;",
     "uint64_t loop_end_fp = (uint32_t)(voice->loop_end << PRG32_AUDIO_FP_SHIFT);"),
    ("loop length computed in 32 bits", "audio_mixer.c",
     "uint64_t loop_len_fp = (uint64_t)(voice->loop_end - voice->loop_start)\n"
     "                           << PRG32_AUDIO_FP_SHIFT;",
     "uint64_t loop_len_fp = (uint32_t)((voice->loop_end - voice->loop_start)\n"
     "                           << PRG32_AUDIO_FP_SHIFT);"),
    ("the MOD refuses samples over 65535 bytes again", "audio_mod.c",
     "    uint32_t available = offset < size ? size - offset : 0;\n",
     "    if (length > 65535u) {\n      return PRG32_AUDIO_MOD_ERR_SAMPLE;\n    }\n"
     "    uint32_t available = offset < size ? size - offset : 0;\n"),
    ("a one-shot ends one frame late", "audio_mixer.c",
     "  if (index64 >= sample->desc.length) {", "  if (index64 > sample->desc.length) {"),
]


def recorded() -> dict[str, str]:
    vectors = json.loads((GOLDEN / "vectors.json").read_text(encoding="utf-8"))
    vectors = vectors.get("vectors", vectors)
    return {name: vectors[name]["sha256"] for name in OUTPUTS}


def run(work: Path, label: str, expected: dict[str, str]) -> str:
    binary = work / "harness"
    build = subprocess.run(
        ["cc", "-std=c11", "-O1", "-DPRG32_FLASH_RODATA=", f"-I{GOLDEN / 'stubs'}",
         f"-I{work}", f"-I{work / 'include'}", str(GOLDEN / "harness_audio.c"),
         *[str(work / name) for name in SOURCES], "-o", str(binary)],
        capture_output=True, text=True)
    if build.returncode != 0:
        return f"build failed: {build.stderr.strip().splitlines()[0]}"
    out = work / f"out-{label}"
    out.mkdir()
    result = subprocess.run([str(binary), str(out)], capture_output=True, text=True)
    if result.returncode != 0:
        message = result.stderr.strip().splitlines()[-1] if result.stderr.strip() else ""
        return f"caught: exit {result.returncode} {message}"
    differ = [name for name in OUTPUTS
              if hashlib.sha256((out / name).read_bytes()).hexdigest() != expected[name]]
    return f"caught: {', '.join(differ)} differ" if differ else "SURVIVED"


def main() -> int:
    expected = recorded()
    survived = 0
    with tempfile.TemporaryDirectory() as temp:
        base = Path(temp) / "base"
        shutil.copytree(AUDIO, base)
        baseline = run(base, "base", expected)
        print(f"unmutated: {'passes' if baseline == 'SURVIVED' else baseline}")
        if baseline != "SURVIVED":
            return 2
        work = Path(temp) / "before"
        shutil.copytree(AUDIO, work)
        for name in ("audio_internal.h", "audio_mixer.c"):
            text = subprocess.run(["git", "show", f"{BEFORE}:components/prg32_audio/{name}"],
                                  cwd=ROOT, check=True, capture_output=True, text=True).stdout
            (work / name).write_text(text, encoding="utf-8")
        before = run(work, "before", expected)
        print(f"the mixer of {BEFORE} (32-bit positions): {before}")
        if before == "SURVIVED":
            survived += 1
        for index, (what, name, old, new) in enumerate(MUTATIONS):
            work = Path(temp) / f"m{index}"
            shutil.copytree(AUDIO, work)
            source = (work / name).read_text(encoding="utf-8")
            if source.count(old) != 1:
                print(f"{what}: text not found once in {name}")
                return 2
            (work / name).write_text(source.replace(old, new), encoding="utf-8")
            verdict = run(work, str(index), expected)
            survived += verdict == "SURVIVED"
            print(f"{what}: {verdict}")
    total = len(MUTATIONS) + 1
    print(f"{total} mutations (with the mixer of {BEFORE}), {total - survived} caught, {survived} survived")
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
