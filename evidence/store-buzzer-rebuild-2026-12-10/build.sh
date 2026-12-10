#!/usr/bin/env bash
# Rebuild the four Store cartridges that called the retired buzzer (ABI 1.18).
# Source: the PRG32 tree the Store 1.0.0 packages were built from (9510494),
# with only the buzzer calls moved to the 8-voice audio API. Run from a PRG32
# checkout with ESP-IDF sourced: bash build.sh <rebuild dir>
set -euo pipefail
R=$1
build() {  # name entry-prefix
  for arch in qemu esp32c6; do
    python3 -m prg32 cartridge build "$R/$1/src.c" --portable --entry-prefix "$2" \
      --name "$1" --architecture "$arch" --out "$R/$1/$1-$arch-core.prg32"
    python3 -m prg32 store attach-metadata "$R/$1/$1-$arch-core.prg32" \
      --metadata "$R/$1/metadata-1.0.1.json" --icon "$R/$1/icon.png" \
      --colophon "$R/$1/colophon-1.0.1.json" --architecture "$arch" \
      --out "$R/$1/$1-1.0.1-$arch.prg32"
  done
}
build poing poing
build devicedemo devicedemo
build frogger frogger_c
build wing_commander wing_commander_c
