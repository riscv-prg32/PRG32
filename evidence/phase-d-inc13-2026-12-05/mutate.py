"""Mutation check of the channel mix per bus and the scheduled mix calls
(Phase D increment 13).

Each mutation changes one rule added in increment 13 to the audio engine
(audio_internal.h, audio_mixer.c, audio_assets.c, audio_schedule.c,
audio_tracker.c) in a copy of the sources, builds the golden audio harness
against the copy, and runs it. A mutation is caught when the harness stops on
a check (exit 4) or one of its audio outputs differs from the recorded golden
vectors (the legacy outputs included: a mutation of the shared mix changes
them). The repository's own files are never changed.

Usage (from the repository root): python3 evidence/phase-d-inc13-2026-12-05/mutate.py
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
MUTATIONS = [
    ("the music bus takes the SFX volume table", "audio_internal.h",
     "static inline uint8_t *prg32_audio_mix_volume(uint8_t bus) {\n"
     "    return (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_PER_BUS &&\n"
     "            bus == PRG32_AUDIO_BUS_SFX)",
     "static inline uint8_t *prg32_audio_mix_volume(uint8_t bus) {\n"
     "    return (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_PER_BUS)"),
    ("the SFX bus keeps the shared pan table", "audio_internal.h",
     "static inline int8_t *prg32_audio_mix_pan(uint8_t bus) {\n"
     "    return (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_PER_BUS &&\n"
     "            bus == PRG32_AUDIO_BUS_SFX)",
     "static inline int8_t *prg32_audio_mix_pan(uint8_t bus) {\n"
     "    return (false && bus == PRG32_AUDIO_BUS_SFX)"),
    ("synth voices mixed with the shared channel volume", "audio_mixer.c",
     "    pcm = (pcm * prg32_audio_mix_volume(voice->bus)[channel]) >> 8;\n"
     "    pcm = (pcm * bus_gain(voice->bus)) >> 8;\n"
     "    return (pcm * g_prg32_audio.master_volume) >> 9;",
     "    pcm = (pcm * g_prg32_audio.channel_volume[channel]) >> 8;\n"
     "    pcm = (pcm * bus_gain(voice->bus)) >> 8;\n"
     "    return (pcm * g_prg32_audio.master_volume) >> 9;"),
    ("PCM voices mixed with the shared channel volume", "audio_mixer.c",
     "  pcm = (pcm * prg32_audio_mix_volume(voice->bus)[channel]) >> 8;\n  // The voice's bus",
     "  pcm = (pcm * g_prg32_audio.channel_volume[channel]) >> 8;\n  // The voice's bus"),
    ("a start writes its volume into the shared mix", "audio_mixer.c",
     "  prg32_audio_mix_volume(bus)[chosen] = volume;",
     "  g_prg32_audio.channel_volume[chosen] = volume;"),
    ("a start writes its pan into the shared mix", "audio_mixer.c",
     "  prg32_audio_mix_pan(bus)[chosen] = pan;",
     "  g_prg32_audio.channel_pan[chosen] = pan;"),
    ("entering the per-bus mode does not copy the shared mix", "audio_mixer.c",
     "    memcpy(g_prg32_audio.sfx_channel_volume, g_prg32_audio.channel_volume,\n"
     "           sizeof(g_prg32_audio.sfx_channel_volume));\n", ""),
    ("choosing the per-bus mode again copies the mix again", "audio_mixer.c",
     "  if (mode == PRG32_AUDIO_MIX_PER_BUS &&\n"
     "      g_prg32_audio.mix_mode != PRG32_AUDIO_MIX_PER_BUS) {",
     "  if (mode == PRG32_AUDIO_MIX_PER_BUS) {"),
    ("an unknown mix mode accepted", "audio_mixer.c",
     "  if (mode != PRG32_AUDIO_MIX_SHARED && mode != PRG32_AUDIO_MIX_PER_BUS) {\n"
     "    return -1;\n  }\n", ""),
    ("a pan moves the voice of the other bus", "audio_mixer.c",
     "      (g_prg32_audio.mix_mode == PRG32_AUDIO_MIX_SHARED ||\n"
     "       g_prg32_audio.voices[channel].bus == bus)) {",
     "      true) {"),
    ("the cartridge's channel volume always sets the music mix", "audio_mixer.c",
     "  prg32_audio_set_channel_volume_bus(channel, volume,\n"
     "                                     g_prg32_audio.channel_bus[channel]);",
     "  prg32_audio_set_channel_volume_bus(channel, volume, PRG32_AUDIO_BUS_MUSIC);"),
    ("a cartridge note takes the music bus's pan", "audio_mixer.c",
     "                          channel_pan_for(channel, cartridge_bus(channel)));",
     "                          channel_pan_for(channel, PRG32_AUDIO_BUS_MUSIC));"),
    ("a tracker note takes the cartridge bus's pan", "audio_mixer.c",
     "                        channel_pan_for(channel, bus), bus);",
     "                        channel_pan_for(channel, cartridge_bus(channel)), bus);"),
    ("the track's SET_VOLUME sets the channel's cartridge mix", "audio_tracker.c",
     "      prg32_audio_set_channel_volume_bus(event->arg0, event->arg1,\n"
     "                                         PRG32_AUDIO_BUS_MUSIC);",
     "      prg32_audio_set_channel_volume(event->arg0, event->arg1);"),
    ("the track's SET_PAN sets the channel's cartridge mix", "audio_tracker.c",
     "      prg32_audio_set_channel_pan_bus(event->arg0, (int8_t)event->arg1,\n"
     "                                      PRG32_AUDIO_BUS_MUSIC);",
     "      prg32_audio_set_channel_pan(event->arg0, (int8_t)event->arg1);"),
    ("a tracker note reads the SFX volume", "audio_tracker.c",
     "prg32_audio_mix_volume(PRG32_AUDIO_BUS_MUSIC)[channel]",
     "prg32_audio_mix_volume(PRG32_AUDIO_BUS_SFX)[channel]"),
    ("a cartridge load keeps the per-bus mode", "audio_assets.c",
     "    g_prg32_audio.mix_mode = PRG32_AUDIO_MIX_SHARED;\n", ""),
    ("a cartridge load keeps the SFX mix", "audio_assets.c",
     "        g_prg32_audio.sfx_channel_volume[i] = 255;\n", ""),
    ("a scheduled volume acts on channel 0", "audio_schedule.c",
     "      prg32_audio_set_channel_volume(call.channel, call.volume);",
     "      prg32_audio_set_channel_volume(0, call.volume);"),
    ("a scheduled pan keeps no pan", "audio_schedule.c",
     "      .kind = PRG32_AUDIO_SCHEDULED_CHANNEL_PAN,\n      .channel = channel,\n"
     "      .pan = pan,\n",
     "      .kind = PRG32_AUDIO_SCHEDULED_CHANNEL_PAN,\n      .channel = channel,\n"),
    ("a scheduled bus volume ignored", "audio_schedule.c",
     "      prg32_audio_set_bus_volume(call.bus, call.volume);\n", ""),
    ("a scheduled tempo keeps no tempo", "audio_schedule.c",
     "      .bpm = bpm,\n", ""),
    ("the queue runs before the tracker at a boundary", "audio_mixer.c",
     "      prg32_audio_tracker_step(elapsed_ms);\n      prg32_audio_mod_step(elapsed_ms);\n"
     "      prg32_audio_voices_step(elapsed_ms);\n      prg32_audio_schedule_run();",
     "      prg32_audio_schedule_run();\n      prg32_audio_tracker_step(elapsed_ms);\n"
     "      prg32_audio_mod_step(elapsed_ms);\n      prg32_audio_voices_step(elapsed_ms);"),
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
