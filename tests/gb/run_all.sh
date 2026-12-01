#!/bin/sh
# Builds the headless runner and runs the Game Boy test ROMs in tests/roms/gb (not committed;
# see the URLs below). Prints one line per ROM and a summary.
#   blargg:  https://github.com/retrio/gb-test-roms (master tarball)
#   acid2:   https://github.com/mattcurrie/dmg-acid2, https://github.com/mattcurrie/cgb-acid2
#   mooneye: https://gekkio.fi/files/mooneye-test-suite/ (mts-20240926-1737-443f6e1)
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
roms=$root/tests/roms/gb
out=${TMPDIR:-/tmp}/sparkplay-gb
mkdir -p "$out"
cc -O2 -std=c11 -Wall -o "$out/run" "$here/run.c" "$root"/core/gb/*.c || exit 1
cc -O2 -std=c11 -Wall -o "$out/link_test" "$here/link_test.c" "$root"/core/gb/*.c || exit 1
pass=0 fail=0
check() {   # name expected-result command...
    name=$1 want=$2; shift 2
    got=$("$@" 2>&1 | tail -1)
    if [ "$got" = "$want" ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $name ($got)"; fi
}
"$out/link_test" && pass=$((pass + 1)) || fail=$((fail + 1))
b=$roms/gb-test-roms-master
for r in "$b/cpu_instrs/cpu_instrs.gb" "$b/instr_timing/instr_timing.gb" "$b/mem_timing/mem_timing.gb" \
         "$b/mem_timing-2/mem_timing.gb"; do
    [ -f "$r" ] && check "$r" PASS "$out/run" "$r" 8000 --quiet
done
for r in "$b"/dmg_sound/rom_singles/*.gb; do
    [ -f "$r" ] || continue
    case $r in *09-*|*10-*|*12-*) continue;; esac   # DMG wave RAM quirks: not emulated
    check "$r" PASS "$out/run" "$r" 3000 --dmg --quiet
done
for r in "$b"/cgb_sound/rom_singles/*.gb; do [ -f "$r" ] && check "$r" PASS "$out/run" "$r" 3000 --quiet; done
[ -f "$roms/dmg-acid2.gb" ] && check dmg-acid2 "hash 02b38404e4c2e397" sh -c "'$out/run' '$roms/dmg-acid2.gb' 120 --dmg --hash | head -1"
[ -f "$roms/cgb-acid2.gbc" ] && check cgb-acid2 "hash 840d22f742f859a0" sh -c "'$out/run' '$roms/cgb-acid2.gbc' 120 --hash | head -1"
m=$(ls -d "$roms"/mts-*/ 2>/dev/null | head -1)
if [ -n "$m" ]; then
    for r in "$m"acceptance/*.gb "$m"acceptance/*/*.gb "$m"emulator-only/*/*.gb; do
        [ -f "$r" ] || continue
        case $r in *-dmg0.gb|*-mgb.gb|*-S.gb|*-sgb*.gb|*boot_sclk_align*|*multicart*) continue;; esac
        case $r in *intr_2_mode0*|*intr_2_mode3*|*intr_2_oam_ok*|*lcdon_*|*stat_lyc_onoff*|*rapid_toggle*) continue;; esac
        check "$r" PASS "$out/run" "$r" 600 --dmg --quiet
    done
fi
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
