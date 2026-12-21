#!/bin/bash
# The Windows build checked under Wine against the Linux build (Cab603's TECHNICAL 16).
# Run from a game's folder (core603.conf: PROGRAM, HEADLESS, SETS and the first's
# EEPROM, RACE; LINUX_BUILD, default build). Needs build/ (Linux) and build-win/ (core/tools/build_windows.sh),
# wine, roms/.
#   core/tools/dev/win_check.sh [import|race|jit|kept|window|all]   (default all)
# Prints one line a check: same / DIFFERENT; work in out/win/.
. "$(dirname "$0")/../game_conf.sh"
H=${HEADLESS:-core603_headless}; PROG=${PROGRAM:-core603}
LIN=${LINUX_BUILD:-build}   # the Linux build folder (core603.conf)
SET1=${SETS%% *}; EE=$(game_eeprom $SET1)
W=out/win; mkdir -p $W
export WINEDEBUG=-all
# no Mono / Gecko install prompt: a new prefix's wineboot otherwise waits on it for ever
export WINEDLLOVERRIDES="mscoree,mshtml="
what=${1:-all}
same() { if cmp -s "$1" "$2"; then echo "  same: $3"; else echo "  DIFFERENT: $3 ($1 $2)"; FAIL=1; fi; }
P="${RACE:+$RACE,}${RACE_GAS:+$RACE_GAS-3600:gas}"
race() {   # $1 name, rest: env; a race to 3600, shots every 600, both builds
    local n=$1; shift
    for b in lin win; do
        rm -rf $W/$n-$b; mkdir -p $W/$n-$b/s
        if [ -n "$EE" ]; then cp "$EE" $W/$n-$b/s/eeprom.bin; fi
    done
    env "$@" $LIN/$H --frames 3600 --shot-every 600 --out $W/$n-lin --save $W/$n-lin/s --no-sound --press $P > $W/$n-lin.log 2>&1
    env "$@" timeout 1800 wine build-win/$H.exe --frames 3600 --shot-every 600 --out $W/$n-win --save $W/$n-win/s --no-sound --press $P > $W/$n-win.log 2>&1
    for f in $W/$n-lin/f*.png; do same "$f" "$W/$n-win/$(basename $f)" "$n $(basename $f)"; done
    same $W/$n-lin/s/eeprom.bin $W/$n-win/s/eeprom.bin "$n eeprom"
}
FAIL=0
if [ $what = import ] || [ $what = all ]; then
    echo "import (roms/ -> data/, byte-equal with ours):"
    rm -rf $W/data; timeout 600 wine build-win/$H.exe --import $W/data > $W/import.log 2>&1
    for set in $SETS; do
        [ -d data/$set ] || continue
        for f in data/$set/*.bin; do same "$f" "$W/data/$set/$(basename $f)" "$set/$(basename $f)"; done
    done
fi
if [ $what = race ] || [ $what = all ]; then echo "race, interpreter:"; race interp M3_NO_JIT=1; fi
if [ $what = jit ] || [ $what = all ]; then echo "race, recompiler (all compiled first):"; race jit M3_JIT_WAIT=1 M3_NO_JIT_CACHE=1; fi
if [ $what = kept ] || [ $what = all ]; then   # the kept code (cache/<set>/code-win-x86_64.bin): made, then loaded
    echo "race, recompiler, the kept code made:"; race kept1 M3_JIT_WAIT=1
    echo "race, recompiler, the kept code loaded:"; race kept2 M3_JIT_WAIT=1 M3_JIT_TIMES=1
    grep -h "kept code" $W/kept2-win.log | tr -d '\r'
fi
if [ $what = window ] || [ $what = all ]; then
    echo "window (menu at 3 s, race picture at frame 3400): $W/window/"
    rm -rf $W/window; mkdir -p $W/window/s/$SET1
    if [ -n "$EE" ]; then cp "$EE" $W/window/s/$SET1/eeprom.bin; fi
    printf 'game = %s\n' $SET1 > $W/window/s/settings.ini
    M3_UI_SHOTS=3 timeout 120 wine build-win/$PROG.exe --save $W/window/s --size 960x540 --unthrottled \
        --frames 3600 --press $P --shot-at 3400 --shot-dir $W/window > $W/window.log 2>&1
    ls $W/window/*.png 2>/dev/null | sed 's/^/  /' || echo "  no pictures (see $W/window.log)"
fi
exit $FAIL
