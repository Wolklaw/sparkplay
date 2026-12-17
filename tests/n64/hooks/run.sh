#!/bin/sh
# Tests the Zelda enhancements (free camera, no shake, fast text, no low-HP beep, skip intro, no Navi call, fast chests, D-pad in menus, fast songs with the short Song of Time swirl, warp song arrival, Song of Double Time swirl and Song of Soaring departure, fast mask changes, skip area intros, D-pad boots and tunics, D-pad items, full-detail Link, start where saved, autosave, far actors, fast block push, music and effects volume, cheats for health, magic, ammo and rupees, Start in cutscenes, Majora's Mask masks in Ocarina of Time, Link's size) on the real game:
# Ocarina of Time in Kokiri Forest, Majora's Mask in South Clock Town. Needs a ROM: N64_ROM=path
# (default /tmp/gcoot/zle.z64). The game runs translated (tools/n64rec) on the builds it knows:
# GameCube US, Master Quest, N64 1.0 and Majora's Mask N64 US; any other build runs in the
# interpreter. The first run converts the ROM (about two minutes) and builds the gameplay state
# (a few minutes), both cached in $out. Screenshots land in $out/shots.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
rom=${N64_ROM:-/tmp/gcoot/zle.z64}
if [ ! -f "$rom" ]; then echo "no ROM at $rom: skipped"; exit 0; fi
out=${TMPDIR:-/tmp}/n64-hooks-test
mkdir -p "$out/shots"
rev=$(od -An -tu1 -j63 -N1 "$rom" | tr -d ' ')
code=$(dd if="$rom" bs=1 skip=59 count=4 2>/dev/null)
crc=$(od -An -tx1 -j16 -N4 "$rom" | tr -d ' ')
state="$out/forest-$crc.bin"
[ "$code" = NZSE ] && state="$out/clocktown-$crc.bin"
so="$out/$crc.so"      # one per ROM: GameCube US and Master Quest share code and revision
case "$code$rev" in
    CZLE15|CZLE0|NZSE0) ;;
    *) so=- ;;  # no translation for this build: interpreter only
esac
if [ "$so" != - ] && [ ! -f "$so" ]; then
    python3 -I "$root/tools/n64rec/n64rec.py" "$rom" -o "$out/c" --build "$so"
fi
gcc -std=gnu11 -O2 -frounding-math -ffp-contract=off -Wall -Wextra -I"$root/core" \
    "$here/hooks_test.c" "$root/core/spark64.c" "$root"/core/n64/*.c -lm -ldl -o "$out/hooks_test"
"$out/hooks_test" "$rom" "$so" "$out/shots" "$state"
