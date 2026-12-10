#!/usr/bin/env python3
"""One PowerPC routine of a game's program, and who calls it, in a few
hundred lines at most (developer tool; nothing it prints is committed).

    tools/dev/fn.py ADDR [--set dayto2pe|daytona2|scudplus] [--frame N] [--len BYTES]
                         [--press SCRIPT] [--no-callers]

The program runs from RAM (copied there at boot), so the game is run on our
board to FRAME (default 3070: a BEGINNER race loading, with the usual
inputs) and its RAM dumped once to out/ram/<set>-<frame>.ram (kept for the
next call). ADDR is disassembled with MAME's unidasm, from ADDR (or the
routine's start: the last `blr` before it, with --whole) for LEN bytes
(default 0x100, at most 0x400). Callers: every `bl` / `b` in RAM whose
target is ADDR. Write what you learn into tools/dev/program_map.csv.
"""
import argparse, os, struct, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RACE = "1300:coin,1400:start,1500-1560:start,2200-2260:start,2900-99999:gas"
EEPROMS = {"dayto2pe": "ref/mame-nv-single/dayto2pe/eeprom", "daytona2": "ref/nv-ours/daytona2-single.bin",
           "scudplus": "ref/nv-ours/scudplus-single.bin"}


def ram_dump(game, frame, press):
    path = os.path.join(ROOT, "out", "ram", f"{game}-{frame}.ram")
    if os.path.exists(path) and press == RACE:
        return path
    os.makedirs(os.path.dirname(path), exist_ok=True)
    save = tempfile.mkdtemp(prefix="fn-", dir=os.path.join(ROOT, "out"))
    ee = os.path.join(ROOT, EEPROMS[game])
    if os.path.exists(ee):
        subprocess.run(["cp", ee, os.path.join(save, "eeprom.bin")], check=True)
    cmd = [os.path.join(ROOT, "build", "cab603_headless"), "--data", f"data/{game}", "--frames", str(frame),
           "--out", save, "--save", save, "--no-sound", "--dump-ram", path, "--press", press]
    r = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["rm", "-rf", save])
    if r.returncode != 0 or not os.path.exists(path):
        sys.exit(f"fn.py: the run to frame {frame} failed")
    return path


def callers(ram, target):
    out = []
    for pc in range(0, len(ram) - 3, 4):
        w = struct.unpack_from(">I", ram, pc)[0]
        if w >> 26 != 18 or w & 2:          # b / bl, relative only
            continue
        li = w & 0x03FFFFFC
        if li & 0x02000000:
            li -= 0x04000000
        if (pc + li) & 0xFFFFFFFF == target:
            out.append((pc, "bl" if w & 1 else "b"))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("addr", type=lambda s: int(s, 16))
    ap.add_argument("--set", default="dayto2pe", choices=sorted(EEPROMS))
    ap.add_argument("--frame", type=int, default=3070)
    ap.add_argument("--len", type=lambda s: int(s, 16), default=0x100)
    ap.add_argument("--press", default=RACE)
    ap.add_argument("--whole", action="store_true", help="start at the routine's start (after the last blr before ADDR)")
    ap.add_argument("--no-callers", action="store_true")
    a = ap.parse_args()
    ram = open(ram_dump(a.set, a.frame, a.press), "rb").read()
    start, n = a.addr & ~3, min(a.len, 0x400) & ~3
    if a.whole:
        p = start - 4
        while p > 0 and p > start - 0x2000 and struct.unpack_from(">I", ram, p)[0] != 0x4E800020:
            p -= 4
        start = p + 4
    with tempfile.NamedTemporaryFile(suffix=".bin") as f:
        f.write(ram[start:start + n]); f.flush()
        r = subprocess.run(["unidasm", f.name, "-arch", "powerpc", "-basepc", hex(start), "-norawbytes"],
                           capture_output=True, text=True)
    print(f"; {a.set} RAM at frame {a.frame}, {start:#x}..{start + n:#x}")
    sys.stdout.write(r.stdout)
    if not a.no_callers:
        c = callers(ram, a.addr)
        print(f"; branches to {a.addr:#x}: {len(c)}" + ("" if c else " (none direct: called through a pointer?)"))
        for pc, k in c[:40]:
            print(f";   {k} at {pc:#x}")


if __name__ == "__main__":
    main()
