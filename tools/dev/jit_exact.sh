#!/usr/bin/env bash
# The recompiler against the interpreter (Cab603's TECHNICAL.md 8): the same
# scripted race twice, the PC and cycle count at every slice end and the RAM
# at the end compared. Run from a game's folder (its core603.conf: HEADLESS,
# the first of SETS and its EEPROM, JIT_RACE the inputs).
#   core/tools/dev/jit_exact.sh [FRAMES]   (default 3000); extra env for both runs from the caller
# REGRESS_BUILD: the build folder to check (default build), as a game's regress.sh has it
set -euo pipefail
. "$(dirname "$0")/../game_conf.sh"
. "$(dirname "$0")/check_lock.sh"
F=${1:-3000}
R=${JIT_RACE:?core603.conf has no JIT_RACE}
H=${REGRESS_BUILD:-build}/${HEADLESS:-core603_headless}
EE=$(game_eeprom ${SETS%% *})
for m in jit nojit; do
  rm -rf out/x_$m; mkdir -p out/x_$m
  if [ -n "$EE" ]; then cp "$EE" out/x_$m/eeprom.bin; fi
done
M3_PC_FILE=out/x_jit/pc.bin $H --frames "$F" --out out/x_jit --save out/x_jit --no-sound --press "$R" \
  --pc-hist 0 --dump-ram out/x_jit/ram.bin > out/x_jit/log.txt 2>&1 &
M3_NO_JIT=1 M3_PC_FILE=out/x_nojit/pc.bin $H --frames "$F" --out out/x_nojit --save out/x_nojit --no-sound --press "$R" \
  --pc-hist 0 --dump-ram out/x_nojit/ram.bin > out/x_nojit/log.txt 2>&1
wait
grep recompiler out/x_jit/log.txt || true
cmp out/x_jit/pc.bin out/x_nojit/pc.bin && cmp out/x_jit/ram.bin out/x_nojit/ram.bin && echo "EXACT ($F frames)"
