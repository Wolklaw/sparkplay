#!/bin/sh
# Converts a ROM with tools/n64rec, builds the translation and the comparison, and runs the
# game in the interpreter (stopping at block boundaries) and in translated code, comparing
# everything every 500 frames. The default script picks a file, gets into Link's house (gameplay
# from about frame 14800), walks and opens the pause menu, so the default 19000 frames cover
# 4200 of gameplay and take about 17 minutes. Pass a smaller number for a quick look (1500 is the
# title screen and file select). The script is made for Ocarina of Time; with another game it
# still compares, just without reaching gameplay (difftest's REC_STATE=path starts from a saved
# state instead). Needs a ROM: N64_ROM=path (default /tmp/gcoot/zle.z64).
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
rom=${N64_ROM:-/tmp/gcoot/zle.z64}
frames=${1:-19000}
if [ ! -f "$rom" ]; then echo "no ROM at $rom: skipped"; exit 0; fi
out=${TMPDIR:-/tmp}/n64rec-test
mkdir -p "$out"
python3 -I "$root/tools/n64rec/n64rec.py" "$rom" -o "$out/c" --build "$out/game.so"
gcc -std=gnu11 -O2 -frounding-math -ffp-contract=off -Wall -Wextra -I"$root/core" \
    "$here/difftest.c" "$root/core/spark64.c" "$root"/core/n64/*.c -lm -ldl -o "$out/difftest"
"$out/difftest" "$rom" "$out/game.so" "$frames" 500
