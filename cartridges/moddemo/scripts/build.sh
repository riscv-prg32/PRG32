#!/usr/bin/env bash
# Build the MOD Demo as a portable cartridge: scripts/build.sh [esp32c6|qemu]
# (the architecture only names the output; the cartridge is the same).
# Needs the ESP-IDF environment (RISC-V compiler), from any folder.
set -euo pipefail

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
prg32_repo="${PRG32_REPO:-"$project_dir/../.."}"
architecture="${1:-${PRG32_ARCHITECTURE:-esp32c6}}"
python_bin="${PYTHON:-python3}"
export PYTHONPATH="$prg32_repo${PYTHONPATH:+:$PYTHONPATH}"

mkdir -p "$project_dir/build"
"$python_bin" "$project_dir/scripts/make_song.py" --out "$project_dir/src/moddemo_song.h" \
  --mod "$project_dir/build/eight-lanes.mod"

# audio_mod_extended: firmware without the 8-channel MOD player (before
# Phase D increment 12) refuses the cartridge instead of playing nothing.
(cd "$prg32_repo" && "$python_bin" -m prg32 cartridge build \
  "$project_dir/src/moddemo.c" \
  --portable \
  --entry-prefix moddemo \
  --name MODDemo \
  --required-feature audio_mod_extended \
  --out "$project_dir/build/moddemo-$architecture.prg32")

echo "$project_dir/build/moddemo-$architecture.prg32"
