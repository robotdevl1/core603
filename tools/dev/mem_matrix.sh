#!/bin/bash
# The memory-growth matrix (Cab603's memory-growth plan step 2): the same long
# headless run in several kinds, each printing a memory line every 1000
# frames (--mem-every) to out/mem/<kind>.txt. Two at a time (RSS is per
# process; the timing does not matter here). Run from a game's folder.
#   core/tools/dev/mem_matrix.sh [FRAMES] [KIND...]   (default 30000, every kind)
# Kinds: attract, race (RACE, gas from RACE_GAS), races (RACE_LOOP every
# RACE_LOOP_EVERY frames), and the game's own (core603.conf: MEM_KINDS,
# each MEM_<kind>="ENV|ARGS", the race's inputs added); MEM_RACE_ARGS goes
# with the races.
. "$(dirname "$0")/../game_conf.sh"
. "$(dirname "$0")/check_lock.sh"
FRAMES=${1:-30000}; shift
KINDS=${*:-attract race ${MEM_KINDS:-} races}
mkdir -p out/mem
H=build/${HEADLESS:-core603_headless}
EE=$(game_eeprom ${SETS%% *})
PRESS="${RACE:+$RACE,}${RACE_GAS:+$RACE_GAS-$FRAMES:gas}"
# race after race: RACE_LOOP's frames moved on by RACE_LOOP_EVERY each time
LOOP=""
if [ -n "${RACE_LOOP:-}" ]; then
  for ((b = 1300; b < FRAMES; b += ${RACE_LOOP_EVERY:-6000})); do
    IFS=, read -ra steps <<< "$RACE_LOOP"
    for s in "${steps[@]}"; do
      f=${s%%:*}; k=${s#*:}
      if [[ $f == *-* ]]; then LOOP+="$((b + ${f%-*}))-$((b + ${f#*-})):$k,"; else LOOP+="$((b + f)):$k,"; fi
    done
  done
fi
run() {   # kind, extra env, args...
  local k=$1 e=$2; shift 2
  rm -rf "out/mem/save_$k"; mkdir -p "out/mem/save_$k"
  if [ -n "$EE" ]; then cp "$EE" "out/mem/save_$k/eeprom.bin"; fi
  local t0=$SECONDS
  env $e $H --frames "$FRAMES" --save "out/mem/save_$k" --mem-every 1000 "$@" > "out/mem/$k.log" 2>&1
  grep '^mem' "out/mem/$k.log" > "out/mem/$k.txt"
  echo "$k: $((SECONDS - t0)) s, $(head -1 "out/mem/$k.txt" | awk '{print $6}') -> $(tail -1 "out/mem/$k.txt" | awk '{print $6}') MB RSS"
}
one() {
  case $1 in
    attract) run attract "" --no-sound ;;
    race)    run race "" --no-sound ${MEM_RACE_ARGS:-} --press "$PRESS" ;;
    races)   run races "" --no-sound ${MEM_RACE_ARGS:-} --press "${LOOP%,}" ;;
    *)
      local v="MEM_$1"
      [ -n "${!v:-}" ] || { echo "unknown kind $1"; return; }
      run "$1" "${!v%%|*}" ${!v#*|} --press "$PRESS" ;;
  esac
}
set -- $KINDS
while (($#)); do
  one "$1" & shift
  if (($#)); then one "$1" & shift; fi
  wait
done
