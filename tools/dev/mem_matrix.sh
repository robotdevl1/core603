#!/bin/bash
# The memory-growth matrix (the memory-growth plan step 2): the same long
# headless run in several kinds, each printing a memory line every 1000
# frames (--mem-every) to out/mem/<kind>.txt. Two at a time (RSS is per
# process; the timing does not matter here).
#   tools/dev/mem_matrix.sh [FRAMES] [KIND...]   (default 30000, every kind)
# Kinds: attract race scud scud_gpu scud_nojit scud_sound races
cd "$(dirname "$0")/../.." || exit 1
FRAMES=${1:-30000}; shift
KINDS=${*:-attract race scud scud_gpu scud_nojit scud_sound races}
mkdir -p out/mem
RACE="1300:coin,1400:start,1500-1560:start,2200-2260:start,2900-$FRAMES:gas"
# race after race: coin and start every 6000 frames (a BEGINNER race and its ending fit)
LOOP=""
for ((b = 1300; b < FRAMES; b += 6000)); do
  LOOP+="$b:coin,$((b + 100)):start,$((b + 200))-$((b + 260)):start,$((b + 900))-$((b + 960)):start,$((b + 1600))-$((b + 5500)):gas,"
done
run() {   # kind, extra env, args...
  local k=$1 e=$2; shift 2
  rm -rf "out/mem/save_$k"; mkdir -p "out/mem/save_$k"
  cp ref/mame-nv-single/dayto2pe/eeprom "out/mem/save_$k/eeprom.bin"
  local t0=$SECONDS
  env $e build/cab603_headless --frames "$FRAMES" --save "out/mem/save_$k" --mem-every 1000 "$@" > "out/mem/$k.log" 2>&1
  grep '^mem' "out/mem/$k.log" > "out/mem/$k.txt"
  echo "$k: $((SECONDS - t0)) s, $(head -1 "out/mem/$k.txt" | awk '{print $4}') -> $(tail -1 "out/mem/$k.txt" | awk '{print $4}') MB RSS"
}
one() {
  case $1 in
    attract)    run attract "" --no-sound ;;
    race)       run race "" --no-sound --drive 3000 --press "$RACE" ;;
    scud)       run scud "" --no-sound --scud-course 1 --drive 3000 --press "$RACE" ;;
    scud_gpu)   run scud_gpu "" --no-sound --scud-course 1 --drive 3000 --press "$RACE" --gpu 480x270 ;;
    scud_nojit) run scud_nojit "M3_NO_JIT=1" --no-sound --scud-course 1 --drive 3000 --press "$RACE" ;;
    scud_sound) run scud_sound "" --scud-course 1 --drive 3000 --press "$RACE" ;;
    races)      run races "" --no-sound --drive 3000 --press "${LOOP%,}" ;;
    *) echo "unknown kind $1" ;;
  esac
}
set -- $KINDS
while (($#)); do
  one "$1" & shift
  if (($#)); then one "$1" & shift; fi
  wait
done
