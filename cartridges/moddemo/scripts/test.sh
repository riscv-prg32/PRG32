#!/usr/bin/env bash
# Fast checks of the MOD Demo (no firmware build): the generated song is up
# to date and valid, and the cartridge source compiles against the headers.
set -euo pipefail
project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
prg32_repo="${PRG32_REPO:-"$project_dir/../.."}"
python3 "$project_dir/scripts/make_song.py" --out "$project_dir/src/moddemo_song.h" --check
python3 "$project_dir/tests/test_song.py"
cc -std=c17 -Wall -Wextra -Werror -fsyntax-only \
  -I"$prg32_repo/components/prg32/include" \
  -I"$prg32_repo/components/prg32_audio/include" \
  -I"$project_dir/src" \
  "$project_dir/src/moddemo.c"
echo "All MOD Demo checks passed."
