"""Mutation check of the voice handles, the sample release and the MOD
order-table check (Phase D increment 14).

Each mutation changes one rule added in increment 14 to the audio engine
(audio_mixer.c, audio_assets.c, audio_mod.c) in a copy of the sources, builds
the golden audio harness against the copy, and runs it. A mutation is caught
when the harness stops on a check (exit 4) or one of its audio outputs differs
from the recorded golden vectors. The repository's own files are never
changed. The firmware's load and unload order (prg32_cart.c) is checked by
cart_storage.txt, which golden.py compares.

Usage (from the repository root): python3 evidence/phase-d-inc14-2026-12-05/mutate.py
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

import golden  # noqa: E402  (the AUD0 blocks golden.py passes to the harness)
SOURCES = ["audio_mixer.c", "audio_mod.c", "audio_schedule.c", "audio_synth.c",
           "audio_assets.c", "audio_tracker.c"]

# (what the mutation breaks, file, original text, mutated text)
# Two mutations tried and dropped as equivalent (no input can tell them apart):
# accepting a handle's voice up to CONFIG_PRG32_AUDIO_MAX_VOICES instead of the
# voice count (voices past the count never play), and release_sample stopping
# synth voices too (a synth voice's sample_id is a synth id, 0x8000 and up,
# never a table sample).
MUTATIONS = [
    ("a start keeps the voice's generation", "audio_mixer.c",
     "  uint32_t generation =\n      (voice->generation + 1u) & PRG32_AUDIO_VOICE_GENERATION_MASK;",
     "  uint32_t generation = voice->generation & PRG32_AUDIO_VOICE_GENERATION_MASK;"),
    ("the wrap gives generation 0", "audio_mixer.c",
     "  voice->generation = generation ? generation : 1u;",
     "  voice->generation = generation;"),
    ("a MOD start keeps the voice's generation", "audio_mixer.c",
     "  voice_clear_for_start(voice);\n  /* A 9xx offset",
     "  { uint32_t g = voice->generation; memset(voice, 0, sizeof(*voice));"
     " voice->generation = g; }\n  /* A 9xx offset"),
    ("a handle ignores its generation", "audio_mixer.c",
     "  if (!voice->active || voice->generation != generation) {",
     "  if (!voice->active) {"),
    ("a handle of an ended voice still acts", "audio_mixer.c",
     "  if (!voice->active || voice->generation != generation) {",
     "  if (voice->generation != generation) {"),
    ("a stale handle not counted", "audio_mixer.c",
     "    g_prg32_audio.loss[PRG32_AUDIO_LOSS_STALE]++;\n", ""),
    ("the query counts a stale handle", "audio_mixer.c",
     "  int playing = voice_of_handle(handle) != NULL;",
     "  int playing = voice_for_call(handle) != NULL;"),
    ("a refused start returns -1", "audio_mixer.c",
     "  return started == START_REFUSED_RESERVED ? PRG32_AUDIO_VOICE_ERR_RESERVED\n"
     "                                           : PRG32_AUDIO_VOICE_ERR_STALE;",
     "  return PRG32_AUDIO_VOICE_ERR_STALE;"),
    ("note_handle sets a timer for a note that did not start", "audio_mixer.c",
     "  if (started >= 0 && duration_ms != 0) {",
     "  if (channel < g_prg32_audio.max_voices && duration_ms != 0) {"),
    ("voice_stop releases a synth note instead", "audio_mixer.c",
     "  if (voice) {\n    voice->active = false;\n  }\n  prg32_audio_unlock();\n"
     "  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;\n}\n\nint prg32_audio_voice_release",
     "  if (voice) {\n    if (voice->synth) prg32_audio_synth_release(voice, 22050u);"
     " else voice->active = false;\n  }\n  prg32_audio_unlock();\n"
     "  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;\n}\n\nint prg32_audio_voice_release"),
    ("voice_release stops a synth note at once", "audio_mixer.c",
     "    if (voice->synth) {\n      prg32_audio_synth_release(voice, g_prg32_audio.config.sample_rate);\n"
     "    } else {\n      voice->active = false;\n    }\n  }\n  prg32_audio_unlock();\n"
     "  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;\n}\n\nint prg32_audio_voice_set_volume",
     "    voice->active = false;\n  }\n  prg32_audio_unlock();\n"
     "  return voice ? 0 : PRG32_AUDIO_VOICE_ERR_STALE;\n}\n\nint prg32_audio_voice_set_volume"),
    ("voice_set_volume sets the channel's mix", "audio_mixer.c",
     "    voice->volume = volume;\n  }\n  prg32_audio_unlock();",
     "    g_prg32_audio.channel_volume[voice - g_prg32_audio.voices] = volume;\n  }\n"
     "  prg32_audio_unlock();"),
    ("voice_set_pan does not clamp", "audio_mixer.c",
     "int prg32_audio_voice_set_pan(int handle, int8_t pan) {\n  if (pan < PRG32_AUDIO_PAN_LEFT) {\n"
     "    pan = PRG32_AUDIO_PAN_LEFT;\n  }\n  if (pan > PRG32_AUDIO_PAN_RIGHT) {\n"
     "    pan = PRG32_AUDIO_PAN_RIGHT;\n  }\n",
     "int prg32_audio_voice_set_pan(int handle, int8_t pan) {\n"),
    ("voice_set_pitch changes a synth voice", "audio_mixer.c",
     "  } else if (voice->synth || voice->mod_sample) {",
     "  } else if (voice->mod_sample) {"),
    ("voice_set_pitch ignores the pitch", "audio_mixer.c",
     "    voice->step_fp = pitch_to_step(pitch);\n  }\n  prg32_audio_unlock();\n  return result;",
     "    voice->step_fp = pitch_to_step(1024);\n  }\n  prg32_audio_unlock();\n  return result;"),
    ("release_sample leaves its voices playing", "audio_assets.c",
     "            voice->active = false;\n            stopped++;",
     "            stopped++;"),
    ("release_sample keeps the sample", "audio_assets.c",
     "    memset(&g_prg32_audio.samples[sample_id], 0, sizeof(g_prg32_audio.samples[sample_id]));\n",
     ""),
    ("the MOD reads an order past its patterns", "audio_mod.c",
     "  if (M.orders[M.order] >= M.pattern_count) {",
     "  if (M.orders[M.order] > 127u) {"),
]

def recorded() -> dict[str, str]:
    vectors = json.loads((GOLDEN / "vectors.json").read_text(encoding="utf-8"))
    vectors = vectors.get("vectors", vectors)
    return {name: entry["sha256"] for name, entry in vectors.items()
            if name.startswith("audio_")}


def run(work: Path, label: str, expected: dict[str, str],
        blocks: list[tuple[str, Path]]) -> str:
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
    arguments = [str(binary), str(out)]
    for name, block in blocks:
        arguments += [name, str(block)]
    result = subprocess.run(arguments, capture_output=True, text=True)
    if result.returncode != 0:
        message = result.stderr.strip().splitlines()[-1] if result.stderr.strip() else ""
        return f"caught: exit {result.returncode} {message}"
    # The 8-voice build's outputs (the 32-voice-only ones are not written).
    differ = sorted(path.name for path in out.iterdir()
                    if path.name in expected and
                    hashlib.sha256(path.read_bytes()).hexdigest() != expected[path.name])
    if differ:
        shown = ", ".join(differ[:3]) + (f" and {len(differ) - 3} more" if len(differ) > 3 else "")
        return f"caught: {shown} differ"
    return "SURVIVED"


def main() -> int:
    expected = recorded()
    survived = 0
    with tempfile.TemporaryDirectory() as temp:
        blocks = golden.pack_audio_blocks(Path(temp))
        base = Path(temp) / "base"
        shutil.copytree(AUDIO, base)
        baseline = run(base, "base", expected, blocks)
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
            verdict = run(work, str(index), expected, blocks)
            survived += verdict == "SURVIVED"
            print(f"{what}: {verdict}")
    print(f"{len(MUTATIONS)} mutations, {len(MUTATIONS) - survived} caught, {survived} survived")
    return 1 if survived else 0


if __name__ == "__main__":
    sys.exit(main())
