# (2026-12-05, the Marijuana Wallpaper) building-material inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Every 4-byte slot of building materials' 392 B drawing data from +0x120: a value or the texture patched there. Read only.
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]; mats = [int(a) for a in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def rel(b, f):
    o = struct.unpack_from("<i", b, f)[0]
    return (f + o if o else -1), u32(b, f + 4)
r = resource_at([i for i in range(n) if key(i)[1] == 0xbea8708a][0])
dp, dn = rel(r, 4 + 0xc); pp, pn = rel(r, 4 + 0x14); tp, tn = rel(r, 4 + 0x1c)
def tname(i):
    a, l = rel(r, tp + i * 0x60 + 0x50)
    return r[a:a + l].decode("latin1").split("_")[-2] + "_" + r[a:a + l].decode("latin1").split("_")[-1] if a >= 0 else "?"
pt = {}
for i in range(pn):
    typ, off, size, par = struct.unpack_from("<IIII", r, pp + i * 16)
    pt[off] = ("fb%d" % par) if typ == 1 else tname(par)
for o in range(0, 392, 4):
    row = []
    for m in mats:
        at = (m - 128) * 392 + o
        if at in pt: row.append(pt[at][-22:]); continue
        u = u32(r, dp + at); f = struct.unpack_from("<f", r, dp + at)[0]
        row.append(("%.4g" % f) if 1e-6 < abs(f) < 1e7 else hex(u))
    print("+0x%03x  %s" % (o, "  ".join("%22s" % v for v in row)))
