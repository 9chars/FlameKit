# (2026-12-13, cube looks) every texture patch point of the given building material numbers in the game's drawing
# table: the material's byte offset (set*60 + field) -> texture name. usage: python3 -I bmmat.py <game> <kfc.py> <number>...
import sys, struct
game, kfcpy, nums = sys.argv[1], sys.argv[2], [int(x) for x in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
def blob(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return at + o, c
def string(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return r[at + o:at + o + c].decode('latin1', 'replace')
for i in range(n):
    g, t, part = key(i)
    if t != 0xbea8708a: continue
    r = bytes(resource_at(i))
    pa, pn = blob(r, 4 + 0x14)
    ta, tn = blob(r, 4 + 0x1c)
    for m in nums:
        L = m - 128
        print('material', m)
        for k in range(pn):
            ty, off, sz, ix = struct.unpack_from('<4I', r, pa + k * 16)
            if L * 392 <= off < (L + 1) * 392:
                o = off - L * 392
                tx = ta + ix * 96
                w, h, lv, fmt = struct.unpack_from('<HHBB', r, tx)
                print('  set %d +0x%02x type %d: %d %dx%d f%d %s' % (o // 60, o % 60, ty, ix, w, h, fmt, string(r, tx + 0x50) if ty == 0 else ''))
