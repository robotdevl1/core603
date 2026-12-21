#!/usr/bin/env python3
"""Summary of OUT/crom_touch.bin (a game's headless program with M3_CROM_LOG=1): the banked
ROM read for the first time in each frame range, as runs of 4 KB pages.

    core/tools/dev/crom_touch.py OUT/crom_touch.bin [FROM-UNTIL ...] [--min KB]
"""
import array, sys

def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    min_kb = 4
    if "--min" in sys.argv:
        min_kb = int(sys.argv[sys.argv.index("--min") + 1])
        args.remove(str(min_kb))
    if not args:
        sys.exit(__doc__)
    t = array.array("I", open(args[0], "rb").read())
    ranges = [tuple(map(int, r.split("-"))) for r in args[1:]] or [(0, 1 << 30)]
    for a, b in ranges:
        pages = [i for i, v in enumerate(t) if v and a <= v - 1 < b]
        runs = []
        for p in pages:
            if runs and p == runs[-1][1] + 1: runs[-1][1] = p
            else: runs.append([p, p])
        print(f"frames {a}-{b}: {len(pages) * 4} KB in {len(runs)} runs")
        for r0, r1 in runs:
            kb = (r1 - r0 + 1) * 4
            if kb < min_kb: continue
            fr = [t[i] - 1 for i in range(r0, r1 + 1)]
            print(f"  {r0 * 4096:07x}-{(r1 + 1) * 4096:07x} {kb:6d} KB  frames {min(fr)}-{max(fr)}")

if __name__ == "__main__":
    main()
