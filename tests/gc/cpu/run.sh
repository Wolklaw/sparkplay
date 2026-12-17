#!/bin/sh
# Builds the harness against core/gc/gekko.c and runs every case in cases.py.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out=${TMPDIR:-/tmp}/gekko-test
mkdir -p "$out"
gcc -std=gnu11 -O2 -g -I"$root/core" -frounding-math -ffp-contract=off -Wall -Wextra -Wno-unused-parameter \
    "$here/harness.c" "$root/core/gc/gekko.c" -lm -o "$out/harness"
python3 -I "$here/cases.py" > "$out/cases.txt"
"$out/harness" "$out/cases.txt"
# Second pass through the recompiler (set NOJIT=1 to skip): every case is run again as one
# gekko_run so the JIT executes it, and must meet the same expectations.
if [ -z "$NOJIT" ]; then JIT_DIFF=1 "$out/harness" "$out/cases.txt"; fi
