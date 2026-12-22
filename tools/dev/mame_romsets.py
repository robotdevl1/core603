#!/usr/bin/env python3
"""Developer tool: read the ROM tables of MAME's Model 3 driver into
the game's table (core603.conf's ROMSETS: what core603's tools/romtool.py
and the program's ROM import use), for the sets core603.conf's SETS names. Not needed by players.

The tables are facts about the boards (chip names, CRC-32s, sizes, where
each chip loads and how), as listed in MAME 0.289's src/mame/sega/model3.cpp
(BSD-3-Clause, R. Belmont, Ville Linde and others), plus each set's 315-5881
key. No ROM data is read or written.

Usage: core/tools/dev/mame_romsets.py [ref/mame-src] > tools/romsets.json
       (from the game's folder; the output where its ROMSETS says)
"""
import json, os, re, sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import game_conf

# MAME's load macros as (bytes per group, reverse each group, bytes skipped
# after each group) = ROMX_LOAD's ROM_GROUP*, ROM_REVERSE, ROM_SKIP.
METHODS = {
    "ROM_LOAD": (1, False, 0),
    "ROM_LOAD16_WORD_SWAP": (2, True, 0),
    "ROM_LOAD64_WORD_SWAP": (2, True, 6),
    "ROM_LOAD_VROM": (2, False, 14),     # model3.cpp: ROM_GROUPWORD | ROM_SKIP(14)
}

# The driver's machine config and init for the sets known here (a game's
# SETS must be among them; add a set's line from model3.cpp's GAME lines) (model3.cpp GAME lines),
# put in our terms: board step, sound boards.
BOARDS = {
    "dayto2pe": {"step": "2.1", "cpu_mhz": 166, "security": "315-5881",
                 "music": "dsb2", "rombank2": True},
    "daytona2": {"step": "2.1", "cpu_mhz": 166, "security": "315-5881",
                 "music": "dsb2", "rombank2": True},
    "scudplus": {"step": "1.5", "cpu_mhz": 100, "security": None,
                 "music": "dsbz80", "rombank2": False},
    "getbassur": {"step": "1.0", "cpu_mhz": 66, "security": None,
                  "music": None, "rombank2": False},
    "eca": {"step": "2.1", "cpu_mhz": 166, "security": "315-5881",
            "music": None, "rombank2": False},
}


def num(s):
    return int(s.strip(), 0)


def parse(src, name):
    m = re.search(r"ROM_START\(\s*%s\s*\)(.*?)ROM_END" % re.escape(name), src, re.S)
    if not m:
        sys.exit(f"{name}: no ROM_START")
    body = re.sub(r"//[^\n]*|/\*.*?\*/", "", m.group(1), flags=re.S)
    regions, key, cur = [], None, None
    for line in body.splitlines():
        line = line.strip()
        if not line:
            continue
        r = re.match(r"ROM_REGION(\d*)(_BE|_LE)?\(\s*([^,]+),\s*\"([^\"]+)\",\s*([^)]*)\)", line)
        if r:
            width = int(r.group(1) or 8) // 8
            cur = {"tag": r.group(4), "size": num(r.group(3)),
                   "big_endian": r.group(2) == "_BE" and width > 1,
                   "erase": r.group(5).strip() not in ("0", ""), "ops": []}
            regions.append(cur)
            continue
        r = re.match(r"(ROM_LOAD\w*)\(\s*\"([^\"]+)\",\s*([^,]+),\s*([^,]+),\s*CRC\(([0-9a-fA-F]+)\)", line)
        if r:
            meth = r.group(1)
            if meth not in METHODS:
                sys.exit(f"{name}: load macro {meth} not handled")
            group, rev, skip = METHODS[meth]
            cur["ops"].append({"op": "load", "name": r.group(2), "offset": num(r.group(3)),
                               "size": num(r.group(4)), "crc": r.group(5).lower(),
                               "group": group, "reverse": rev, "skip": skip})
            continue
        r = re.match(r"ROM_COPY\(\s*\"([^\"]+)\",\s*([^,]+),\s*([^,]+),\s*([^)]+)\)", line)
        if r:
            cur["ops"].append({"op": "copy", "from": r.group(1), "src": num(r.group(2)),
                               "offset": num(r.group(3)), "size": num(r.group(4))})
            continue
        r = re.match(r"ROM_PARAMETER\(\s*\":315_5881:key\",\s*\"([0-9a-fA-F]+)\"\s*\)", line)
        if r:
            key = r.group(1).lower()
            continue
        # a region only filled (Get Bass's empty "cpu2" and "dsb"): no chip in
        # it, left out below with the other regions that load none
        if re.match(r"ROM_FILL\(\s*0x0+,\s*[^,]+,\s*0x0+\s*\)", line):
            continue
        sys.exit(f"{name}: line not understood: {line}")
    return [r for r in regions if r["ops"]], key


def scsi_base(src, init):
    """Where the set's init function puts the 53C810 (Step 1.x), as hex, or None."""
    m = re.search(r"void model3_state::%s\(\)\s*\{(.*?)\n\}" % init, src, re.S)
    if not m:
        return None
    a = re.search(r"install_readwrite_handler\((0x[0-9a-f]+),[^;]*scsi_r", m.group(1))
    return "%08x" % int(a.group(1), 16) if a else None


def mpc106(src, init):
    """Whether the set's init function asks for the MPC106 bridge on Step 1.x."""
    m = re.search(r"void model3_state::%s\(\)\s*\{(.*?)\n\}" % init, src, re.S)
    return bool(m and re.search(r"m_step15_with_mpc106\s*=\s*true", m.group(1)))


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "ref/mame-src"
    src = open(f"{root}/src/mame/sega/model3.cpp", encoding="utf-8").read()
    out = {"source": "MAME 0.289 src/mame/sega/model3.cpp (BSD-3-Clause)", "sets": {}}
    sets = game_conf.sets(game_conf.load())
    for name in sets:
        if name not in BOARDS:
            sys.exit(f"{name}: not in BOARDS (mame_romsets.py): add its line")
        g = re.search(r"GAME\(\s*\d+,\s*%s,\s*(\w+),[^\"]*\"[^\"]*\",\s*\"([^\"]+)\"" % name, src)
        init = re.search(r"GAME\(\s*\d+,\s*%s,(?:[^,]*,){3}\s*model3_state,\s*(\w+)," % name, src).group(1)
        regions, key = parse(src, name)
        out["sets"][name] = dict(BOARDS[name], description=g.group(2),
                                 parent=None if g.group(1) == "0" else g.group(1),
                                 key_5881=key, scsi=scsi_base(src, init), regions=regions)
        if mpc106(src, init):   # only where it is (the other sets' tables stay as they were)
            out["sets"][name]["bridge"] = "mpc106"
    json.dump(out, sys.stdout, indent=1)
    sys.stdout.write("\n")


if __name__ == "__main__":
    main()
