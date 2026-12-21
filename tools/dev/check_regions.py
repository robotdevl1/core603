#!/usr/bin/env python3
"""Developer check: core603's tools/romtool.py's memories against MAME's own.

Runs MAME on each set of the game's table with tools/mame/region_samples.lua (50,000 sampled
bytes of every region), compares them with romtool's regions, and checks
the fast VROM interleave against MAME's interleave_vroms loop on 200,000
groups. Needs MAME and ref/roms (the game's zips also in roms/).

Usage: core/tools/dev/check_regions.py [SET ...]   (from the game's folder)
"""
import collections, os, random, subprocess, sys, tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import romtool

SAMPLES_LUA = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "mame", "region_samples.lua")
ZIPS = [os.path.join("roms", z) for z in os.listdir("roms") if z.endswith(".zip")]


def mame_samples(name, tmp):
    out = os.path.join(tmp, name + ".txt")
    subprocess.run(["mame", name, "-rompath", "ref/roms", "-video", "none", "-sound", "none",
                    "-nothrottle", "-seconds_to_run", "1", "-cfg_directory", tmp,
                    "-nvram_directory", tmp, "-noplugins",
                    "-autoboot_script", SAMPLES_LUA],
                   env=dict(os.environ, SAMPLES_OUT=out), stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL, timeout=300)
    return out


def main():
    table = romtool.load_table(None)
    ok = True
    with tempfile.TemporaryDirectory() as tmp:
        for name in sys.argv[1:] or list(table):
            s = table[name]
            found = romtool.scan(ZIPS, {op["crc"] for op in romtool.chips_of(s)})
            regs = romtool.build_regions(s, found)
            seen, bad = collections.Counter(), collections.Counter()
            for line in open(mame_samples(name, tmp)):
                tag, off, val = line.split()
                tag = tag.lstrip(":")
                if tag not in regs:
                    continue                    # e.g. the billboard, not ours
                seen[tag] += 1
                if regs[tag][int(off)] != int(val):
                    bad[tag] += 1
            v1, v2 = regs["user3"], regs["user4"]
            fast = romtool.interleave_vroms(v1, v2)
            u16 = lambda b, k: b[2 * k] | b[2 * k + 1] << 8
            start = 0x1000000 if len(v1) <= 0x1000000 else 0
            rnd, errs = random.Random(1), 0
            for _ in range(200000):
                i = rnd.randrange(start, 0x2000000) & ~15
                j = (i - start) // 2
                for x in range(8):
                    errs += u16(fast, i + x) != u16(v1, (j + x) ^ 1)
                    errs += u16(fast, i + x + 8) != u16(v2, (j + x) ^ 1)
            good = not bad and not errs and len(seen) == len(regs)
            ok &= good
            print(f"{name}: {sum(seen.values())} bytes in {len(seen)} regions, "
                  f"{sum(bad.values())} differ {dict(bad) or ''}; VROM interleave {errs} differ: "
                  + ("OK" if good else "FAILED"))
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
