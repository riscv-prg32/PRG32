"""Mutation check of the MOD player (Phase D increment 9).

Each mutation changes one rule of components/prg32_audio/audio_mod.c (or its
hooks in audio_mixer.c) in a copy of the sources, builds the golden audio
harness against the copy, and runs it. A mutation is caught when the harness
stops on a check (exit 4) or its MOD outputs differ from the recorded golden
vectors. The repository's own files are never changed.

Usage (from the repository root): python3 evidence/phase-d-inc9-2026-12-04/mutate.py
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
OUTPUTS = ["audio_mod.txt", "audio_mod_mono.pcm", "audio_mod_stereo.pcm"]

# (what the mutation breaks, file, original text, mutated text)
MUTATIONS = [
    ("arpeggio steps by tick mod 2", "audio_mod.c",
     "uint8_t step = (uint8_t)(M.tick % 3u);", "uint8_t step = (uint8_t)(M.tick % 2u);"),
    ("vibrato depth / 64 instead of / 128", "audio_mod.c",
     "* ch->vib_depth) >> 7);", "* ch->vib_depth) >> 6);"),
    ("tone portamento overshoots its target", "audio_mod.c",
     "ch->period = (uint16_t)(p > ch->target ? ch->target : p);", "ch->period = (uint16_t)p;"),
    ("volume 0..64 scaled without rounding", "audio_mod.c",
     "((uint32_t)volume * 255u + 32u) / 64u", "((uint32_t)volume * 255u) / 64u"),
    ("Paula clock off by 1 Hz", "audio_mod.c",
     "#define MOD_PAULA_HZ 3546895u", "#define MOD_PAULA_HZ 3546896u"),
    ("Bxx drops the row of a Dxx before it", "audio_mod.c",
     "      if (!break_seen) {\n        M.jump_row = 0;\n      }",
     "      M.jump_row = 0;"),
    ("5xy without its volume slide", "audio_mod.c",
     "    case 0x5:\n      tone_porta(ch);\n      slide_volume(ch, ch->param);",
     "    case 0x5:\n      tone_porta(ch);"),
    ("Dxx row read as hexadecimal", "audio_mod.c",
     "uint8_t target_row = (uint8_t)(ex * 10u + ey);",
     "uint8_t target_row = (uint8_t)(ex * 16u + ey);"),
    ("E6x loops once more", "audio_mod.c",
     "} else if (--ch->loop_count != 0) {", "} else if (ch->loop_count-- != 0) {"),
    ("EEx repeats re-read the row", "audio_mod.c",
     "if (M.tick == 0 && !M.repeat_row) {", "if (M.tick == 0) {"),
    ("a one-word loop counts as a loop", "audio_mod.c",
     "if (loop_length > 2 && loop_start < played) {",
     "if (loop_length >= 2 && loop_start < played) {"),
    ("missing pattern data accepted", "audio_mod.c",
     "if (patterns_end > size) {", "if (patterns_end > size + 1024u) {"),
    ("a tick of 2400 units", "audio_mod.c",
     "#define MOD_TICK_UNITS 2500u", "#define MOD_TICK_UNITS 2400u"),
    ("finetune read unsigned", "audio_mod.c",
     "(int8_t)(finetune >= 8 ? (int)finetune - 16 : (int)finetune)", "(int8_t)finetune"),
    ("E9x retriggers once, at tick x", "audio_mod.c",
     "if (ex == 0x9 && ey && M.tick % ey == 0) {", "if (ex == 0x9 && ey && M.tick == ey) {"),
    ("a sample number alone keeps the old volume", "audio_mod.c",
     "      ch->sample = sample;\n      ch->volume = M.sample_volume[sample - 1u];",
     "      ch->sample = sample;"),
    ("Axy slides down before up", "audio_mod.c",
     "  if (up) {\n    ch->volume", "  if (up && !down) {\n    ch->volume"),
    ("F00 stops being ignored", "audio_mod.c",
     "        break; /* ProTracker stops the song here; PRG32 ignores F00 */",
     "        M.speed = 1;\n        break;"),
    ("a stolen voice is still updated", "audio_mod.c",
     "  if (!voice->active || !voice->mod_sample ||\n      voice->mod_sample < &M.samples[0] ||\n      voice->mod_sample >= &M.samples[PRG32_AUDIO_MOD_SAMPLES]) {",
     "  if (!voice->active) {"),
    ("FLT4 refused", "audio_mod.c",
     ' || memcmp(tag, "FLT4", 4) == 0;', ";"),
    ("MOD not counted as timed work", "audio_mixer.c",
     "g_prg32_audio.tracker.active || g_prg32_audio.mod.active ||",
     "g_prg32_audio.tracker.active ||"),
    ("MOD samples read unsigned", "audio_mixer.c",
     "  if (sample->signed8) {", "  if (0) {"),
    ("stop_all leaves the MOD playing", "audio_mixer.c",
     "  prg32_audio_schedule_clear_locked();\n  prg32_audio_mod_stop_locked();",
     "  prg32_audio_schedule_clear_locked();"),
    ("a MOD start ignores the reserves", "audio_mixer.c",
     "  if (!channel_allowed(channel, bus)) {\n    g_prg32_audio.loss[PRG32_AUDIO_LOSS_RESERVED]++;\n    return START_REFUSED_RESERVED;\n  }\n  prg32_audio_voice_t *voice = &g_prg32_audio.voices[channel];",
     "  prg32_audio_voice_t *voice = &g_prg32_audio.voices[channel];"),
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
