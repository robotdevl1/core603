#!/usr/bin/env python3
"""Developer check (Cab603's stage 12, docs/SHARING.md): no game bytes in what is shared.

1. Pieces of every made game file (data/<set>/*.bin: 32 bytes at every 4 KB,
   only pieces with more than 8 distinct byte values, not counting runs) looked for at every
   offset of each git-tracked file and of the built programs (build/<PROGRAM>,
   build/<HEADLESS>, build-win/*.exe when built, or those given; the names from the
   game's core603.conf). Any copy of 4 KB or more is found.
   Android packages (build-android-app/<PROGRAM>.apk, dist/*.apk) are opened and every file
   inside looked through the same way; a file in one named like game data (.bin, .zip,
   data/, roms/, cache/) is reported too.
2. Long runs of hex digits in tracked text files (32 or more, i.e. 16 bytes
   or more written out), their bytes looked for in the game files too, so a
   ROM dump written as text is found; short ones (addresses, constants) are
   not reported.

Prints a few lines; exit status 1 when anything is found.
Usage: core/tools/dev/check_sharing.py [PROGRAM|FOLDER ...]   (from the game's folder;
a folder, e.g. the guide's built site build/guide-site, is looked through file by file)
"""
import glob, os, re, subprocess, sys, zipfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import game_conf

CONF = game_conf.load(required=False)
PROGRAMS = [n for n in (CONF.get("PROGRAM"), CONF.get("HEADLESS")) if n]

STEP, PIECE = 0x1000, 32


def counting(p):
    """a run of 8-, 16- or 32-bit numbers in steps of one size (also in fonts and tables)"""
    for n in (1, 2, 4):
        for order in ("big", "little"):
            v = [int.from_bytes(p[i:i + n], order) for i in range(0, len(p), n)]
            if len({b - a for a, b in zip(v, v[1:])}) == 1:
                return True
    return False


def pieces():
    out = {}
    for f in sorted(glob.glob("data/*/*.bin")):
        rom = open(f, "rb").read()
        for o in range(0, len(rom) - PIECE, STEP):
            p = rom[o:o + PIECE]
            if len(set(p)) > 8 and not counting(p):
                out.setdefault(p, (f, o))
    return out


def scan(path, data, ps):
    hits = []
    for o in range(len(data) - PIECE + 1):
        w = data[o:o + PIECE]
        if w in ps:
            hits.append((o, ps[w]))
            if len(hits) > 3:
                break
    return hits


def main():
    if not glob.glob("data/*/*.bin"):
        print("no data/<set>/*.bin: make the sets first (core/tools/romtool.py)")
        return 2
    ps = pieces()
    games = {f: open(f, "rb").read() for f in sorted(glob.glob("data/*/*.bin"))}
    print(f"{len(ps)} pieces from {len(games)} game files")
    tracked = subprocess.run(["git", "ls-files", "-z"], capture_output=True, check=True).stdout.decode().split("\0")
    tracked = [t for t in tracked if t and os.path.isfile(t)]
    progs = [os.path.join(t, n) for a in sys.argv[1:] for t, _, ns in (os.walk(a) if os.path.isdir(a) else [("", None, [a])]) for n in ns]
    progs = progs or [p for n in PROGRAMS for p in (f"build/{n}", f"build-win/{n}.exe") if os.path.isfile(p)]
    bad = 0
    for path in tracked + progs:
        data = open(path, "rb").read()
        for o, (f, ro) in scan(path, data, ps):
            print(f"FOUND {path} +{o:#x}: {f} +{ro:#x}")
            bad += 1
    apks = [p for p in [f"build-android-app/{n}.apk" for n in PROGRAMS[:1]] + sorted(glob.glob("dist/*.apk")) if os.path.isfile(p) and not sys.argv[1:]]
    for apk in apks:
        with zipfile.ZipFile(apk) as z:
            for name in z.namelist():
                if re.search(r"(^|/)(data|roms|cache)/|\.(bin|zip)$", name):
                    print(f"FOUND {apk}: {name} (named like game data)")
                    bad += 1
                for o, (f, ro) in scan(name, z.read(name), ps):
                    print(f"FOUND {apk}!{name} +{o:#x}: {f} +{ro:#x}")
                    bad += 1
    print(f"pieces: {len(tracked)} tracked files, {len(progs)} programs and {len(apks)} Android packages looked through, {bad} found")
    found = bad
    hexrun = re.compile(rb"(?:[0-9A-Fa-f]{2}[ ,]?(?:0x)?){16,}")
    runs = 0
    for path in tracked:
        data = open(path, "rb").read()
        if b"\0" in data:
            continue
        for m in hexrun.finditer(data):
            digits = re.sub(rb"0x|[ ,]", b"", m.group())
            b = bytes.fromhex(digits[: len(digits) // 2 * 2].decode())
            if len(set(b)) <= 4:
                continue   # fills, masks
            runs += 1
            line = data.count(b"\n", 0, m.start()) + 1
            hit = next((f for f, g in games.items() if b[:16] in g), None)
            print(f"{'FOUND' if hit else 'hex  '} {path}:{line}: {len(b)} bytes{' in ' + hit if hit else ''}")
            bad += bool(hit)
    print(f"hex runs of 16+ bytes: {runs} ({bad - found} in game files)" if runs else "hex runs of 16+ bytes: none")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
