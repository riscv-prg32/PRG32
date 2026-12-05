"""Phase D increment 16: every self-test scenario built on the host as the
boards build it, with PRG32_AUDIO_MIX_FRAMES 128 (CONFIG_PRG32_DISPLAY_QEMU_RGB
0) instead of the golden harness's 441, an -O2 build, and the firmware's own
data copies (components/prg32_audio/selftest/). Run through
prg32_audio_selftest_render(), the call the firmware makes, in an 8-voice
build (ESP32-C6 and QEMU: 35 outputs) and a 32-voice build (ESP32-P4: 37
outputs, voices32 added). Every output must equal its vector in
tests/golden/vectors.json.

Usage (repository root): python3 evidence/phase-d-inc16-2026-12-05/board_cadence_check.py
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
DATA = AUDIO / "selftest"
DRIVER = r'''
#include "audio_internal.h"
#include "prg32_audio_selftest.h"
#include <stdio.h>
#include <stdlib.h>
prg32_audio_state_t g_prg32_audio;
void prg32_audio_lock(void) {}
void prg32_audio_unlock(void) {}
void prg32_audio_wait_ms(uint32_t ms) { (void)ms; }
static FILE *out; static const char *dir;
static void begin(void *c, const char *n, prg32_audio_mode_t m) {
    (void)c; char p[1024];
    snprintf(p, sizeof p, "%s/audio_%s_%s.pcm", dir, n,
             m == PRG32_AUDIO_MODE_STEREO ? "stereo" : "mono");
    out = fopen(p, "wb");
}
static void pcm(void *c, const int16_t *s, size_t n) { (void)c; fwrite(s, 2, n, out); }
static void end(void *c) { (void)c; fclose(out); }
static prg32_audio_selftest_blob_t load(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) exit(6);
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) exit(6);
    fclose(f);
    return (prg32_audio_selftest_blob_t){b, (size_t)n};
}
int main(int argc, char **argv) {
    (void)argc; dir = argv[1];
    if (PRG32_AUDIO_MIX_FRAMES != 128) return 5;
    prg32_audio_selftest_data_t data;
    for (int i = 0; i < PRG32_AUDIO_SELFTEST_DATA_COUNT; ++i) data.blobs[i] = load(argv[2 + i]);
    prg32_audio_selftest_sink_t sink = {0, begin, pcm, end, 0};
    return -prg32_audio_selftest_render(&sink, &data);
}
'''

vectors = json.loads((ROOT / "tests" / "golden" / "vectors.json").read_text())
vectors = vectors.get("vectors", vectors)
failed = False
for voices, expected in ((8, 35), (32, 37)):
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        stubs = work / "stubs"
        shutil.copytree(ROOT / "tests" / "golden" / "stubs", stubs)
        config = stubs / "sdkconfig.h"
        config.write_text(config.read_text().replace(
            "#define CONFIG_PRG32_DISPLAY_QEMU_RGB 1", "#define CONFIG_PRG32_DISPLAY_QEMU_RGB 0"))
        (work / "driver.c").write_text(DRIVER)
        (work / "out").mkdir()
        sources = [work / "driver.c"] + [AUDIO / name for name in (
            "audio_mixer.c", "audio_mod.c", "audio_schedule.c", "audio_synth.c",
            "audio_assets.c", "audio_tracker.c", "audio_selftest.c")]
        subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-function", "-DPRG32_FLASH_RODATA=",
                        f"-DCONFIG_PRG32_AUDIO_MAX_VOICES={voices}",
                        f"-I{stubs}", f"-I{AUDIO}", f"-I{AUDIO / 'include'}",
                        *map(str, sources), "-o", str(work / "driver")], check=True)
        data = [DATA / name for name in ("bachdemo.aud0", "blackjack.aud0", "mod_demo.mod",
                                         "mod8_song.mod")]
        run = subprocess.run([str(work / "driver"), str(work / "out"), *map(str, data)],
                             capture_output=True)
        if run.returncode != 0:
            sys.exit(f"{voices}-voice driver exit {run.returncode}")
        differ = 0
        files = sorted((work / "out").glob("*.pcm"))
        for path in files:
            same = vectors[path.name]["sha256"] == hashlib.sha256(path.read_bytes()).hexdigest()
            differ += not same
            print(f"{voices} voices: {path.name}: {'equal' if same else 'DIFFERS'}")
        print(f"{voices} voices: {len(files)} outputs at PRG32_AUDIO_MIX_FRAMES 128, "
              f"{differ} differ from the vectors")
        failed |= bool(differ) or len(files) != expected
sys.exit(1 if failed else 0)
