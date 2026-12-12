#!/usr/bin/env python3
"""Where the time goes in the kept code (TECHNICAL 17 "Why the inlined helpers
did not help on ARM64"). The kept code file (cache/<set>/code-<os>-<arch>.bin,
version 2) is one executable map in the process; simpleperf's sample addresses
minus that map's start are offsets into its regions laid end to end.

  kept_profile.py CODE.bin DUMP.txt MAPSTART            # classes, hot blocks
  kept_profile.py CODE.bin DUMP.txt MAPSTART --block PC # one block, samples per instruction

DUMP.txt: `simpleperf dump perf.data | grep -E '^ +ip'` (the ip lines);
MAPSTART: the anonymous r-x map of the file's size in /proc/PID/maps (hex).
ARM64 only (the NDK's llvm-objcopy / llvm-objdump; NDK from $ANDROID_NDK or
~/Android/Sdk/ndk/<newest>). Prints counts; --block also that block's
instructions (made on this machine: never shared). The disassembly stays in a
temporary folder.
"""
import argparse, bisect, collections, glob, itertools, os, re, struct, subprocess, tempfile

def load(fn):
    d = open(fn, 'rb').read()
    magic, ver = struct.unpack_from('<II', d, 0)
    nreg, nblk = struct.unpack_from('<II', d, 16)
    o, regs, blks = 24, [], []
    for _ in range(nreg):
        l, = struct.unpack_from('<Q', d, o); o += 8
        regs.append(d[o:o + l]); o += l
    for _ in range(nblk):
        pc, n, r, off = struct.unpack_from('<4I', d, o)
        n &= 0x7fffffff
        o += 24 + 4 * n
        blks.append((pc, n, r, off))
    return ver, regs, blks

def disassemble(regs):
    ndk = os.environ.get('ANDROID_NDK') or sorted(glob.glob(os.path.expanduser('~/Android/Sdk/ndk/*')))[-1]
    bindir = glob.glob(ndk + '/toolchains/llvm/prebuilt/*/bin')[0] + '/'
    base, buf = [], bytearray()
    for r in regs:
        base.append(len(buf)); buf += r
    with tempfile.TemporaryDirectory() as t:
        open(t + '/c.bin', 'wb').write(buf)
        subprocess.run([bindir + 'llvm-objcopy', '-I', 'binary', '-O', 'elf64-littleaarch64', t + '/c.bin', t + '/c.o'], check=True)
        out = subprocess.run([bindir + 'llvm-objdump', '-D', '--no-show-raw-insn', t + '/c.o'], capture_output=True, text=True).stdout
    ins = {}
    for l in out.splitlines():
        p = l.split('\t')
        if len(p) >= 2 and p[0].strip().endswith(':'):
            try: ins[int(p[0].strip()[:-1], 16)] = '\t'.join(p[1:]).strip().split(' <')[0]
            except ValueError: pass
    return base, ins

def classes(A, L):
    cat, ch = {}, set()
    idx = {a: i for i, a in enumerate(A)}
    for i, s in enumerate(L):
        if re.match(r'lsr\s+w\d+, w\d+, #24', s) and i + 1 < len(L) and re.match(r'lsr\s+w\d+, w\d+, #8', L[i + 1]):
            for k in range(11): cat.setdefault(A[i + k], 'byte swap')
        if re.match(r'cmp\s+w\d+, #0x800, lsl #12', s):   # codehit's h_ea >= 0x800000
            for k in range(max(0, i - 8), min(len(L), i + 45)):
                if k > i and L[k].startswith('sxtw'): break
                ch.add(A[k])
    return cat, ch, idx

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('code'); ap.add_argument('dump'); ap.add_argument('mapstart')
    ap.add_argument('--block')
    a = ap.parse_args()
    ver, regs, blks = load(a.code)
    base, ins = disassemble(regs)
    total = sum(len(r) for r in regs)
    lo = int(a.mapstart, 16)
    ips = [int(l.split()[1], 16) for l in open(a.dump) if l.strip().startswith('ip ')]
    offs = [ip - lo for ip in ips if 0 <= ip - lo < total]
    starts = sorted(set(base[b[2]] + b[3] for b in blks)) + [total]
    pcof = {base[b[2]] + b[3]: b[0] for b in blks}
    hits = collections.Counter(offs)
    if a.block:
        pc = int(a.block, 16)
        b = next(b for b in blks if b[0] == pc)
        s = base[b[2]] + b[3]; e = starts[bisect.bisect_right(starts, s)]
        print(f'block {pc:x}: {b[1]} words, {(e - s) // 4} ARM64 instructions, {sum(hits[x] for x in range(s, e, 4))} samples')
        for x in range(s, e, 4):
            if hits[x]: print(f'{hits[x]:5d} +{x - s:05x} {ins.get(x, "?")}')
        return
    A = sorted(ins); L = [ins[x] for x in A]
    cat, ch, idx = classes(A, L)
    for st in starts[:-1]:   # entry: saves, the context's loads
        i = idx.get(st)
        while i is not None and i < len(L) and re.match(r'(sub\s+sp|str\s+(x(19|2\d|30|29)|q\d+), \[(sp|x29)|mov\s+x29, sp|mov\s+x(19|20), (x0|sp)|ldr\s+[xwdq]\d+, \[x2[0-2])', L[i]):
            cat.setdefault(A[i], 'entry'); i += 1
    for i, s in enumerate(L):
        if s.startswith('ret'):
            j = i
            while j > 0 and re.match(r'(ret|add\s+sp|mov\s+x10, x29|ldr\s+(x(19|2\d|30|29)|q\d+|x9), \[x29|str\s+[xwdq]\d+, \[x22|mov\s+w0, w2)', L[j]):
                cat.setdefault(A[j], 'exit'); j -= 1
        elif re.match(r'mov\s+w(\d+), w\1$', s): cat.setdefault(A[i], 'mov wN, wN')
        elif re.match(r'mov\s+x(\d+), #', s): cat.setdefault(A[i], 'mov #imm')
    print(f'kept file version {ver}: {len(blks)} blocks, {len(ins)} instructions; samples {len(ips)}, in translated code {len(offs)} ({100 * len(offs) / max(1, len(ips)):.1f}%)')
    c = collections.Counter(cat.get(o, 'other') for o in offs)
    for k, v in c.most_common(): print(f'  {k:12s} {v:7d} {100 * v / len(offs):5.1f}%')
    n = sum(1 for o in offs if o in ch)
    print(f'  (code-hit tests, overlapping the above: {n}, {100 * n / len(offs):.1f}%)')
    hb = collections.Counter(pcof[starts[bisect.bisect_right(starts, o) - 1]] for o in offs)
    half = next(i for i, s in enumerate(itertools.accumulate(v for _, v in hb.most_common())) if s > len(offs) / 2) + 1
    print(f'hot blocks ({half} of {len(hb)} hold half):', ' '.join(f'{p:x}:{v}' for p, v in hb.most_common(12)))

if __name__ == '__main__':
    main()
