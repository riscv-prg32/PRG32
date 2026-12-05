"""Mutation check of the MOD player's increment 12 rules (Phase D increment 12).

Each mutation changes one rule added in increment 12 to
components/prg32_audio/audio_mod.c (or the E0x filter in audio_mixer.c) in a
copy of the sources, builds the golden audio
harness against the copy, and runs it. A mutation is caught when the harness
stops on a check (exit 4) or its MOD outputs differ from the recorded golden
vectors. The repository's own files are never changed.

Usage (from the repository root): python3 evidence/phase-d-inc12-2026-12-05/mutate.py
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
OUTPUTS = ["audio_mod.txt", "audio_mod_mono.pcm", "audio_mod_stereo.pcm",
           "audio_mod_ext.txt", "audio_mod8_mono.pcm", "audio_mod8_stereo.pcm"]

# (what the mutation breaks, file, original text, mutated text)
MUTATIONS = [
    ("E5x applied after the cell's note", "audio_mod.c",
     "    if (effect == 0xe && ex == 0x5) {\n      ch->finetune = signed_nibble(ey);\n    }\n    if (period) {",
     "    if (period) {"),
    ("a sample number keeps E5x's finetune", "audio_mod.c",
     "      ch->finetune = M.finetune[sample - 1u];\n", ""),
    ("glissando rounds to the note below the period", "audio_mod.c",
     "    if (period >= p) {\n      return p;", "    if (period >= p) {\n      return i ? finetuned(k_periods[i - 1u], finetune) : p;"),
    ("E3x ignored", "audio_mod.c",
     "        ch->glissando = ey != 0;", "        ch->glissando = false;"),
    ("ramp waveform without its second-half fold", "audio_mod.c",
     "    return (uint8_t)(pos < 128 ? index * 8u : 255u - index * 8u);",
     "    return (uint8_t)(index * 8u);"),
    ("waveform 3 as sine", "audio_mod.c",
     "  switch (wave & 3u) {\n  case 0:", "  switch (wave & 3u) {\n  case 3:\n  case 0:"),
    ("E4x +4 ignored on a new note", "audio_mod.c",
     "        if (!(ch->vib_wave & 4u)) {\n          ch->vib_pos = 0;\n        }\n        if (!(ch->trem_wave & 4u)) {\n          ch->trem_pos = 0;\n        }\n        trigger(c, p,",
     "        ch->vib_pos = 0;\n        ch->trem_pos = 0;\n        trigger(c, p,"),
    ("tremolo uses the vibrato waveform", "audio_mod.c",
     "(wave_value(ch->trem_wave, ch->trem_pos)", "(wave_value(ch->vib_wave, ch->trem_pos)"),
    ("8xx read as 0..127 without the offset", "audio_mod.c",
     "  return (int8_t)((int)(value >> 1) - 64);", "  return (int8_t)(value >> 1);"),
    ("E8x as x x 16", "audio_mod.c",
     "ch->pan = pan_from_byte((uint8_t)(ey * 17u));", "ch->pan = pan_from_byte((uint8_t)(ey * 16u));"),
    ("pan not sent to the voice after the start", "audio_mod.c",
     "      voice->pan = M.ch[c].pan;\n", ""),
    ("E0x bit read inverted", "audio_mod.c",
     "        M.filter = (ey & 1u) == 0u;", "        M.filter = (ey & 1u) != 0u;"),
    ("filter coefficient of 3 kHz", "audio_mixer.c",
     "voice->mod_lowpass += ((pcm - voice->mod_lowpass) * PRG32_AUDIO_MOD_FILTER_Q15) >> 15;",
     "voice->mod_lowpass += ((pcm - voice->mod_lowpass) * 18650) >> 15;"),
    ("filter state not following the sample while off", "audio_mixer.c",
     "    } else {\n      voice->mod_lowpass = pcm;\n    }", "    }"),
    ("default pan repeats L R every two channels", "audio_mod.c",
     "  uint8_t lane = c & 3u;\n  return (int8_t)(lane == 0u || lane == 3u ? -32 : 32);",
     "  return (int8_t)((c & 1u) == 0u ? -32 : 32);"),
    ("rows read 4 channels wide", "audio_mod.c",
     "  uint32_t row_size = (uint32_t)M.channels * MOD_CELL_SIZE;",
     "  uint32_t row_size = 4u * MOD_CELL_SIZE;"),
    ("patterns sized for 4 channels", "audio_mod.c",
     "  uint32_t pattern_size = (uint32_t)channels * MOD_CELL_SIZE * MOD_ROWS;",
     "  uint32_t pattern_size = 4u * MOD_CELL_SIZE * MOD_ROWS;"),
    ("more channels than voices accepted", "audio_mod.c",
     "  if (channels > g_prg32_audio.max_voices || channels > PRG32_AUDIO_MOD_MAX_CHANNELS) {",
     "  if (channels > PRG32_AUDIO_MOD_MAX_CHANNELS) {"),
    ("nnCH accepts 33", "audio_mod.c",
     "    return n >= 10 && n <= 32 ? n : 0;", "    return n >= 10 && n <= 33 ? n : 0;"),
    ("0CHN read as 10 channels", "audio_mod.c",
     "is_digit(tag[0]) && tag[0] != '0') {\n    return (uint8_t)(tag[0] - '0');",
     "is_digit(tag[0])) {\n    return (uint8_t)(tag[0] == '0' ? 10 : tag[0] - '0');"),
    ("OKTA refused", "audio_mod.c",
     ' || memcmp(tag, "OKTA", 4) == 0 ||\n      memcmp(tag, "OCTA", 4) == 0) {', ' ||\n      memcmp(tag, "OCTA", 4) == 0) {'),
    ("tick effects only on 4 channels", "audio_mod.c",
     "static void tick_effects(void) {\n  for (uint8_t c = 0; c < M.channels; ++c) {",
     "static void tick_effects(void) {\n  for (uint8_t c = 0; c < 4u && c < M.channels; ++c) {"),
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
