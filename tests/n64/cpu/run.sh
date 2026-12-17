#!/bin/sh
# Builds the harness against core/n64/vr4300.c and runs every case in cases.py.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${TMPDIR:-/tmp}/vr4300-test
mkdir -p "$out"
gcc -std=gnu11 -O2 -g -I"$root/core" -frounding-math -ffp-contract=off -Wall -Wextra -Wno-unused-parameter \
    "$here/harness.c" "$root/core/n64/vr4300.c" -lm -o "$out/harness"
python3 -I "$here/cases.py" > "$out/cases.txt"
"$out/harness" "$out/cases.txt"
