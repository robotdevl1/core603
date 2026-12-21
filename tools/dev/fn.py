#!/usr/bin/env python3
"""One PowerPC routine of a game's program, and who calls it, in a few
hundred lines at most (developer tool; nothing it prints is committed).

    core/tools/dev/fn.py ADDR [--set SET] [--frame N] [--len BYTES]
                              [--press SCRIPT] [--no-callers]

Run from a game's folder: its core603.conf names the sets (the first is the
default), the headless program, the EEPROM each run starts from and the
inputs to a race (RACE, gas from RACE_GAS on; RACE_FRAME).
The program runs from RAM (copied there at boot), so the game is run on our
board to FRAME (default RACE_FRAME: a race loading, with the usual inputs)
and its RAM dumped once to out/ram/<set>-<frame>.ram (kept for the next
call). ADDR is disassembled with MAME's unidasm, from ADDR (or the
routine's start: the last `blr` before it, with --whole) for LEN bytes
(default 0x100, at most 0x400). Callers: every `bl` / `b` in RAM whose
target is ADDR. Write what you learn into the game's map of the program
(Cab603: tools/dev/program_map.csv).
"""
import argparse, os, struct, subprocess, sys, tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import game_conf

CONF = game_conf.load()
ROOT = CONF["ROOT"]
RACE = CONF.get("RACE", "") + (f",{CONF['RACE_GAS']}-99999:gas" if CONF.get("RACE_GAS") else "")
RACE = RACE.strip(",")


def ram_dump(game, frame, press):
    path = os.path.join(ROOT, "out", "ram", f"{game}-{frame}.ram")
    if os.path.exists(path) and press == RACE:
        return path
    os.makedirs(os.path.dirname(path), exist_ok=True)
    save = tempfile.mkdtemp(prefix="fn-", dir=os.path.join(ROOT, "out"))
    ee = game_conf.eeprom(CONF, game)
    if ee and os.path.exists(ee):
        subprocess.run(["cp", ee, os.path.join(save, "eeprom.bin")], check=True)
    cmd = [os.path.join(ROOT, "build", CONF.get("HEADLESS", "core603_headless")), "--data", f"data/{game}", "--frames", str(frame),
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
    sets = game_conf.sets(CONF)
    if not sets:
        sys.exit("fn.py: core603.conf names no SETS")
    ap.add_argument("--set", default=sets[0], choices=sets)
    ap.add_argument("--frame", type=int, default=int(CONF.get("RACE_FRAME", 3070)))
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
