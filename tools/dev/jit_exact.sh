#!/usr/bin/env bash
# The recompiler against the interpreter (TECHNICAL.md 8): the same scripted
# race twice, the PC and cycle count at every slice end and the RAM at the
# end compared. Args: frames (3000), extra env for the translated run.
set -euo pipefail
cd "$(dirname "$0")/../.."
F=${1:-3000}
R='700:coin,800:start,1000-1010:gas,1300-1310:gas,1500-1510:gas,1700-4200:gas'
for m in jit nojit; do rm -rf out/x_$m; mkdir -p out/x_$m; cp ref/mame-nv-single/dayto2pe/eeprom out/x_$m/eeprom.bin; done
M3_PC_FILE=out/x_jit/pc.bin build/cab603_headless --frames "$F" --out out/x_jit --save out/x_jit --no-sound --press "$R" \
  --pc-hist 0 --dump-ram out/x_jit/ram.bin > out/x_jit/log.txt 2>&1 &
M3_NO_JIT=1 M3_PC_FILE=out/x_nojit/pc.bin build/cab603_headless --frames "$F" --out out/x_nojit --save out/x_nojit --no-sound --press "$R" \
  --pc-hist 0 --dump-ram out/x_nojit/ram.bin > out/x_nojit/log.txt 2>&1
wait
grep recompiler out/x_jit/log.txt || true
cmp out/x_jit/pc.bin out/x_nojit/pc.bin && cmp out/x_jit/ram.bin out/x_nojit/ram.bin && echo "EXACT ($F frames)"
