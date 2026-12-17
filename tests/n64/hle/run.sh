#!/bin/sh
# Builds the GPU-path comparison and runs it on a ROM: both paths with the same input, the pictures
# saved side by side in /tmp/hle-out and a similarity printed per frame.
#   run.sh [frames] [list-of-frames]      env: N64_ROM, N64_SO (translation or - for none), HLE_TAG
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
rom=${N64_ROM:-/tmp/gcoot/zle.z64}
so=${N64_SO:--}
frames=${1:-1600}
list=${2:-400,900,1200,1500}
if [ ! -f "$rom" ]; then echo "no ROM at $rom: skipped"; exit 0; fi
out=${TMPDIR:-/tmp}/n64hle-test
mkdir -p "$out" /tmp/hle-out
nice -n 19 gcc -std=gnu11 -O2 -frounding-math -ffp-contract=off -Wall -Wextra -I"$root/core" \
    "$here/hle_test.c" "$root/core/spark64.c" "$root"/core/n64/*.c -lm -ldl -o "$out/hle_test"
nice -n 19 "$out/hle_test" "$rom" "$so" "$frames" "$list" "${HLE_THRESHOLD:-95}"

# Scale determinism: the game must not be able to tell the render scale. Run the same frames at every
# scale and require identical task and triangle counts and an identical hash of the whole machine
# state (RDRAM included, so anything the game wrote or read back). SCALE_CHECK=frames, e.g. 4000,
# turns it on; 4000 is quick enough for CI, 16500 reaches the pause menu (MAP screen) and needs several minutes.
if [ -n "${SCALE_CHECK:-}" ]; then
    n=$SCALE_CHECK
    ref=
    for s in 1 2 3 4; do
        mkdir -p "$out/s$s"
        r=$(HLE_HASH=1 HLE_SCALE=$s "$out/hle_test" "$rom" "$so" "$n" "$n" 0 "" "$out/s$s" | grep "state hash" | tail -1 | sed 's/^frame *[0-9]*: //')
        echo "scale $s: $r"
        if [ -z "$ref" ]; then ref=$r; elif [ "$r" != "$ref" ]; then echo "FAIL: scale $s differs from scale 1"; exit 1; fi
    done
    echo "scale determinism: ok at frame $n"
fi
