#!/usr/bin/env python3
# The rows of each tile layer's map in a --dump-3d .pic that hold more than
# 3 tiles other than 0 / 0x0020 (blank): layer, row, the 16-bit words. Note:
# the words come out in pairs swapped against the screen's order (TECHNICAL
# 10c). To find which tile words a string on the screen uses. Our code (MIT).
# usage: tools/dev/pic_tilemap.py F.pic
import sys
pic = sys.argv[1]
off = 4 + 17*0x100000 + 0x100000
with open(pic,'rb') as f:
    f.seek(off); t = f.read(0x8000)
for layer in range(4):
    base = layer*0x2000
    for y in range(64):
        # 64 tiles a row, 2 bytes each; word order within 32 bits swapped? print raw le16 pairs
        ws = []
        for x in range(64):
            o = base + (y*64 + x)*2
            ws.append(t[o] | t[o+1]<<8)
        nz = [i for i,w in enumerate(ws) if w]
        if sum(1 for w in ws if w not in (0,0x20)) > 3:
            print(layer, y, ' '.join('%04x'%w for w in ws[min(nz):max(nz)+1][:40]))
