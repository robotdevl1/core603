#!/usr/bin/env python3
# The game's 8x16 ASCII font as the tile generator holds it in a --dump-3d
# .pic (TECHNICAL 10c): character c is tile word HI|(c+0x60) (top half) and
# the same | 0x8000 (bottom half), 4 bits a pixel, its palette bank in the
# word. Writes a PPM sheet (0x20-0x7f, 4x). Our code (MIT). The sheet is made
# from the ROMs: out/ only, never committed.
# usage: tools/dev/pic_font.py F.pic OUT.ppm [BASE=1e60]  (BASE: the top half's
# tile word for code 0: Daytona 2 0x1e60, Scud Race Plus 0x0130)
import sys
pic, out = sys.argv[1], sys.argv[2]
base = int(sys.argv[3],16) if len(sys.argv)>3 else 0x1e60
O = 4 + 17*0x100000
with open(pic,'rb') as f:
    f.seek(O); ch = f.read(0x100000); f.read(0x8000); pal = f.read(0x20000)
le32 = lambda b,o: b[o]|b[o+1]<<8|b[o+2]<<16|b[o+3]<<24
def col(i):
    c = le32(pal, (i & 0x7fff)*4)
    if c & 0x8000: return (24,24,40)
    r,g,b = c&31,(c>>5)&31,(c>>10)&31
    return tuple((v<<3)|(v>>2) for v in (r,g,b))
def tile(t):
    pat = ((t<<1)&0x7ffe)|(t>>15); base = ((t>>4)&0x7ff)*16
    return [[col(base + ((le32(ch,(pat*32+y*4)&0xfffff) >> (28-4*x)) & 15)) for x in range(8)] for y in range(8)]
chars = list(range(0x20,0x80)); PER=32; S=4
rows = (len(chars)+PER-1)//PER
W, H = PER*9, rows*17
img = [[(0,0,0)]*W for _ in range(H)]
for i,c in enumerate(chars):
    t = (base + c) & 0x7fff
    for half,tw in enumerate((t, t|0x8000)):
        g = tile(tw)
        for y in range(8):
            for x in range(8): img[(i//PER)*17 + half*8 + y][(i%PER)*9 + x] = g[y][x]
with open(out,'wb') as f:
    f.write(b'P6 %d %d 255\n' % (W*S, H*S))
    for row in img:
        line = b''.join(bytes(p)*S for p in row)
        for _ in range(S): f.write(line)
