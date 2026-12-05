"""Phase D increment 15: the self-test scenarios built on the host as the
boards build them, with PRG32_AUDIO_MIX_FRAMES 128 (CONFIG_PRG32_DISPLAY_QEMU_RGB
0) instead of the golden harness's 441, and an -O2 build. The scenarios time
their calls in PRG32_AUDIO_SELFTEST_FRAMES (441-frame) buffers, so all twelve
outputs must still equal their vectors in tests/golden/vectors.json.

Usage (repository root): python3 evidence/phase-d-inc15-2026-12-05/board_cadence_check.py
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
DRIVER = r'''
#include "audio_internal.h"
#include "prg32_audio_selftest.h"
#include <stdio.h>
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
int main(int argc, char **argv) {
    (void)argc; dir = argv[1];
    if (PRG32_AUDIO_MIX_FRAMES != 128) return 5;
    prg32_audio_selftest_sink_t sink = {0, begin, pcm, end, 0};
    return prg32_audio_selftest_render(&sink);
}
'''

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
    subprocess.run(["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-DPRG32_FLASH_RODATA=", f"-I{stubs}", f"-I{AUDIO}", f"-I{AUDIO / 'include'}",
                    *map(str, sources), "-o", str(work / "driver")], check=True)
    run = subprocess.run([str(work / "driver"), str(work / "out")], capture_output=True)
    if run.returncode != 0:
        sys.exit(f"driver exit {run.returncode}")
    vectors = json.loads((ROOT / "tests" / "golden" / "vectors.json").read_text())
    vectors = vectors.get("vectors", vectors)
    differ = 0
    files = sorted((work / "out").glob("*.pcm"))
    for path in files:
        same = vectors[path.name]["sha256"] == hashlib.sha256(path.read_bytes()).hexdigest()
        differ += not same
        print(f"{path.name}: {'equal' if same else 'DIFFERS'}")
    print(f"{len(files)} outputs at PRG32_AUDIO_MIX_FRAMES 128, {differ} differ from the vectors")
    sys.exit(1 if differ or len(files) != 12 else 0)
