#!/bin/sh
# Builds and runs the GBA checks that need no ROMs: the high-level BIOS calls and the link cable.
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
out=${TMPDIR:-/tmp}/sparkplay-gba
mkdir -p "$out"
fail=0
for t in swi_test link_test; do
    cc -O2 -std=gnu11 -Wall -o "$out/$t" "$here/$t.c" "$root"/core/gba/*.c -lm || exit 1
    "$out/$t" || { echo "FAIL $t"; fail=1; }
done
[ "$fail" = 0 ] && echo "GBA checks passed"
