"""Mutation check of EFx, the MOD player's invert loop (Phase D increment 19).

Each mutation changes one EFx rule in a copy of components/prg32_audio
(audio_mod.c, the mask in audio_internal.h, or its use in audio_mixer.c),
builds the golden audio harness against the copy with golden.py's own build,
and runs it. A mutation is caught when the harness stops on a check or its
MOD outputs differ from the recorded golden vectors. The repository's own
files are never changed.

Usage (from the repository root): python3 evidence/phase-d-inc19-2026-12-07/mutate.py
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
sys.path.insert(0, str(GOLDEN))

import golden  # noqa: E402

SOURCES = ["audio_mixer.c", "audio_mod.c", "audio_schedule.c", "audio_synth.c",
           "audio_assets.c", "audio_tracker.c", "audio_selftest.c"]
OUTPUTS = ["audio_mod.txt", "audio_mod_mono.pcm", "audio_mod_stereo.pcm",
           "audio_mod_ext.txt", "audio_mod8_mono.pcm", "audio_mod8_stereo.pcm",
           "audio_mod_funk.txt", "audio_modfunk_mono.pcm", "audio_modfunk_stereo.pcm"]

# (what the mutation breaks, file, original text, mutated text)
MUTATIONS = [
    ("EF1 adds 6 instead of 5", "audio_mod.c",
     "    0, 5, 6, 7, 8, 10,", "    0, 6, 6, 7, 8, 10,"),
    ("a byte at 127 instead of 128", "audio_mod.c",
     "  if (ch->funk_count < 128u) {", "  if (ch->funk_count < 127u) {"),
    ("the counter keeps counting past 128", "audio_mod.c",
     "  ch->funk_count = 0;\n  if (ch->funk_sample == 0) {", "  if (ch->funk_sample == 0) {"),
    ("the walk starts on the first byte", "audio_mod.c",
     "      ch->funk_pos = 0;\n    }", "      ch->funk_pos = UINT32_MAX;\n    }"),
    ("a sample number keeps the walk where it was", "audio_mod.c",
     "      ch->funk_sample = sample; /* EFx walks this sample's loop from its start */\n      ch->funk_pos = 0;\n",
     "      ch->funk_sample = sample; /* EFx walks this sample's loop from its start */\n"),
    ("no step on the EFx cell's own tick", "audio_mod.c",
     "        ch->funk_speed = ey;\n        funk_update(ch);", "        ch->funk_speed = ey;"),
    ("no step on the ticks after the first", "audio_mod.c",
     "    funk_update(ch); /* EFx runs on every tick, whatever this row's effect */\n", ""),
    ("EF0 does not stop the walk", "audio_mod.c",
     "        ch->funk_speed = ey;", "        if (ey) ch->funk_speed = ey;"),
    ("a sample without a loop walks one byte", "audio_mod.c",
     "      uint32_t span = loop_length > 2u ? loop_length : 2u;",
     "      uint32_t span = loop_length > 2u ? loop_length : 1u;"),
    ("the walk wraps to the second byte", "audio_mod.c",
     "    ch->funk_pos = 0;\n  }\n  if (funk_bitmap(region)) {", "    ch->funk_pos = 1;\n  }\n  if (funk_bitmap(region)) {"),
    ("bitmap bytes rounded down", "audio_mod.c",
     "  uint32_t need = (region->length + 7u) / 8u;", "  uint32_t need = region->length / 8u;"),
    ("a refused sample not counted", "audio_mod.c",
     "    M.funk_refused++;\n", ""),
    ("bits of a byte folded to four", "audio_mod.c",
     "(uint8_t)(1u << (ch->funk_pos & 7u));", "(uint8_t)(1u << (ch->funk_pos & 3u));"),
    ("the voices ignore the inverted bytes", "audio_mixer.c",
     "(uint8_t)(sample->data[index] ^ prg32_audio_mod_funk_mask(sample, index));",
     "sample->data[index];"),
    ("the mask's quick test inverted", "audio_internal.h",
     "    if (mod->funk_used == 0u || sample < &mod->samples[0] ||",
     "    if (mod->funk_used != 0u || sample < &mod->samples[0] ||"),
    ("the region starts at byte 0, not the loop start", "audio_mod.c",
     "    funk->start = loop_start;", "    funk->start = 0;"),
]


def recorded() -> dict[str, str]:
    vectors = json.loads((GOLDEN / "vectors.json").read_text(encoding="utf-8"))
    vectors = vectors.get("vectors", vectors)
    return {name: vectors[name]["sha256"] for name in OUTPUTS}


def run(work: Path, label: str, expected: dict[str, str]) -> str:
    sources = [GOLDEN / "harness_audio.c", *[work / name for name in SOURCES]]
    try:
        binary = golden.build(golden.compiler(), work / "harness", sources,
                              [GOLDEN / "stubs", work, work / "include"])
    except subprocess.CalledProcessError as error:
        return f"build failed: {error}"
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
    print(f"{len(MUTATIONS)} mutations, {len(MUTATIONS) - survived} caught, {survived} survived")
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
