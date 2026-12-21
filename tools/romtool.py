#!/usr/bin/env python3
"""ROM zips -> data/<set>/, the memories as the Model 3 board sees them.

Chips are found by CRC-32 in any of the zips given (any file or zip name;
split or merged sets), checked against the game's romsets.json (MAME
0.289's tables: --table, else core603.conf's ROMSETS), loaded the way MAME loads them, and written as (TECHNICAL.md 1b):

  crom.bin        8 MB   user1 0-8 MB: CPU 0xFF800000-0xFFFFFFFF, big-endian
  crom_bank.bin 128 MB   user1 from 8 MB: the banked windows, bank n at n*8 MB
  vrom.bin       64 MB   the Real3D's VROM as little-endian 32-bit words
                         (MAME's interleave_vroms); unused part zero
  snd_prog.bin           sound 68000 program, big-endian
  snd_samples.bin        SCSP sample ROM, big-endian 16-bit words
  dsb_prog.bin           music board program (DSB2: 68000, big-endian;
                         DSB1: Z80)
  dsb_mpeg.bin           music board MPEG audio ROM
  drive_prog.bin         drive board (force feedback) Z80 program
  romset.json            the set, its board, and the CRC-32 of each file

Usage (from a game's folder):
  core/tools/romtool.py [--list] [-o DATA] [--table JSON] [--set NAME ...] ZIP...
      With no --set, every set complete in the zips is written.
"""
import argparse, json, os, sys, zipfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import game_conf

# MAME region -> our file
FILES = {"audiocpu": "snd_prog.bin", "samples": "snd_samples.bin",
         "mpegcpu": "dsb_prog.bin", "mpeg": "dsb_mpeg.bin",
         "drivebd": "drive_prog.bin"}
VROM_BYTES = 0x4000000


def load_table(path):
    if not path:
        conf = game_conf.load(required=False)
        if not conf.get("ROMSETS"):
            sys.exit("romtool.py: no --table, and no core603.conf with ROMSETS here or above")
        path = os.path.join(conf["ROOT"], conf["ROMSETS"])
    return json.load(open(path))["sets"]


def scan(zips, wanted):
    """CRC -> chip bytes for every chip in `wanted` found in the zips."""
    found = {}
    for path in zips:
        with zipfile.ZipFile(path) as z:
            for info in z.infolist():
                crc = "%08x" % info.CRC
                if crc in wanted and crc not in found:
                    data = z.read(info)
                    if "%08x" % zlib.crc32(data) != crc:
                        sys.exit(f"{path}: {info.filename}: damaged (CRC error)")
                    found[crc] = data
    return found


def chips_of(s):
    return [op for r in s["regions"] for op in r["ops"] if op["op"] == "load"]


def load_op(buf, op, data):
    """MAME's ROMX_LOAD: groups of `group` bytes (reversed if asked) placed
    from `offset`, with `skip` bytes left between groups."""
    if len(data) != op["size"]:
        sys.exit(f"{op['name']}: size {len(data)}, expected {op['size']}")
    g, step = op["group"], op["group"] + op["skip"]
    off = op["offset"]
    n = len(data) // g
    for k in range(g):
        src = g - 1 - k if op["reverse"] else k
        buf[off + k: off + k + n * step: step] = data[src::g]


def build_regions(s, found):
    regions = {}
    for r in s["regions"]:
        buf = bytearray(r["size"])          # unloaded parts read as zero
        for op in r["ops"]:
            if op["op"] == "load":
                load_op(buf, op, found[op["crc"]])
            else:                            # ROM_COPY
                srcbuf = regions.get(op["from"], buf) if op["from"] != r["tag"] else buf
                buf[op["offset"]:op["offset"] + op["size"]] = srcbuf[op["src"]:op["src"] + op["size"]]
        regions[r["tag"]] = buf
    return regions


def interleave_vroms(v1, v2):
    """MAME's interleave_vroms: output 16-bit words alternate eight from
    part 1 and eight from part 2, each pair of words swapped; a part of
    16 MB or less fills only the upper half (as MAME)."""
    def swap_pairs(b):                     # 16-bit word j <-> j^1
        o = bytearray(len(b))
        o[0::4], o[1::4], o[2::4], o[3::4] = b[2::4], b[3::4], b[0::4], b[1::4]
        return o
    start = VROM_BYTES // 2 if len(v1) <= 0x1000000 else 0
    n = (VROM_BYTES - start) // 2            # bytes taken from each part
    a, b = swap_pairs(v1[:n]), swap_pairs(v2[:n])
    out = bytearray(VROM_BYTES)
    body = bytearray(2 * n)
    for k in range(16):
        body[k::32] = a[k::16]
        body[16 + k::32] = b[k::16]
    out[start:] = body
    return out


def write_set(name, s, found, outdir):
    regions = build_regions(s, found)
    d = os.path.join(outdir, name)
    os.makedirs(d, exist_ok=True)
    files = {}

    def put(fname, data):
        open(os.path.join(d, fname), "wb").write(data)
        files[fname] = {"size": len(data), "crc32": "%08x" % zlib.crc32(data)}

    user1 = regions["user1"]
    put("crom.bin", user1[:0x800000])
    put("crom_bank.bin", user1[0x800000:])
    put("vrom.bin", interleave_vroms(regions["user3"], regions["user4"]))
    for tag, data in regions.items():
        leaf = tag.split(":")[-1]
        if leaf in FILES:
            put(FILES[leaf], data)
    info = {k: v for k, v in s.items() if k != "regions"}
    info.update(set=name, files=files,
                chips={op["name"]: op["crc"] for op in chips_of(s)})
    json.dump(info, open(os.path.join(d, "romset.json"), "w"), indent=1)
    return d


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("zips", nargs="+")
    ap.add_argument("-o", "--out", default="data")
    ap.add_argument("--table", help="the sets' table (default: core603.conf's ROMSETS)")
    ap.add_argument("--set", action="append", dest="sets")
    ap.add_argument("--list", action="store_true", help="say what the zips hold; write nothing")
    a = ap.parse_args()
    table = load_table(a.table)
    names = a.sets or list(table)
    for n in names:
        if n not in table:
            sys.exit(f"unknown set {n}; known: {', '.join(table)}")
    wanted = {op["crc"] for n in names for op in chips_of(table[n])}
    found = scan(a.zips, wanted)
    done = 0
    for n in names:
        chips = chips_of(table[n])
        missing = [op["name"] for op in chips if op["crc"] not in found]
        status = "complete" if not missing else f"{len(chips) - len(missing)}/{len(chips)} chips"
        print(f"{n:9} {table[n]['description']}: {status}")
        if a.list:
            for m in missing:
                print(f"          missing {m}")
            continue
        if missing:
            if a.sets:
                sys.exit(f"{n}: missing " + ", ".join(missing))
            continue
        print(f"          -> {write_set(n, table[n], found, a.out)}/")
        done += 1
    if not a.list and not done:
        sys.exit("no complete set in these zips")


if __name__ == "__main__":
    main()
