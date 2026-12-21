#!/bin/bash
# A game's Windows build, cross-compiled here with MinGW-w64 (Cab603's TECHNICAL 16).
# Run from the game's folder; its core603.conf names the programs (PROGRAM,
# HEADLESS), the package (NAME), its PLAY.txt (WIN_PLAY) and the SETS checked:
#   core/tools/build_windows.sh            build-win/<PROGRAM>.exe, <HEADLESS>.exe
#   core/tools/build_windows.sh --package  and dist/<NAME>-win64/ + .zip (shareable:
#                                          no game data, checked)
# Needs: x86_64-w64-mingw32-gcc/g++ (Arch: mingw-w64-gcc), cmake, ninja,
# glslc, a C compiler for this machine. To try it: wine build-win/<PROGRAM>.exe.
set -e
. "$(dirname "$0")/game_conf.sh"
: "${PROGRAM:?core603.conf has no PROGRAM}" "${NAME:?core603.conf has no NAME}"
PACKAGE=0
for a in "$@"; do case $a in --package) PACKAGE=1 ;; *) echo "unknown: $a"; exit 1 ;; esac; done
command -v x86_64-w64-mingw32-g++ >/dev/null || { echo "MinGW-w64 is missing (Arch: sudo pacman -S mingw-w64-gcc)."; exit 1; }
BUILD=build-win
cmake -S . -B $BUILD -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$CORE603/tools/windows/mingw64.cmake" -DD2_FETCH_SDL=ON >/dev/null
ninja -C $BUILD $PROGRAM ${HEADLESS:-}
[ $PACKAGE = 1 ] || exit 0

OUT=dist/$NAME-win64
echo "[package] $OUT"
rm -rf "$OUT" "$OUT.zip"
mkdir -p "$OUT/roms"
cp $BUILD/$PROGRAM.exe "$OUT/$NAME.exe"
x86_64-w64-mingw32-strip "$OUT/$NAME.exe"
if [ -n "${WIN_PLAY:-}" ]; then cp "$WIN_PLAY" "$OUT/PLAY.txt"; fi
cp "$CORE603/assets/fonts/OFL-Outfit.txt" "$OUT/"
# shareable: nothing made from a game inside (TECHNICAL 16)
for set in ${SETS:-}; do
    [ -f data/$set/crom.bin ] || continue
    if python3 - "$OUT/$NAME.exe" data/$set/crom.bin <<'CHK'
import sys
exe = open(sys.argv[1], 'rb').read(); rom = open(sys.argv[2], 'rb').read()
hits = sum(1 for o in range(0, len(rom) - 64, 0x10000) if len(set(rom[o:o + 64])) > 8 and rom[o:o + 64] in exe)
sys.exit(0 if hits else 1)
CHK
    then echo "error: pieces of $set's program ROM inside $NAME.exe"; exit 1; fi
done
python3 - "$OUT" <<'ZIP'
import os, sys, zipfile
out = sys.argv[1]; base = os.path.dirname(out)
with zipfile.ZipFile(out + '.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(out):
        rel = os.path.relpath(root, base)
        z.write(root, rel)
        for f in files:
            if f.endswith('.bin') or '/data' in root or '/cache' in root: sys.exit('error: game data in the package: ' + f)
            z.write(os.path.join(root, f), os.path.join(rel, f))
ZIP
echo "[check] no game data in the package"
echo "Done: $OUT and $OUT.zip ($(du -h "$OUT.zip" | cut -f1))."
