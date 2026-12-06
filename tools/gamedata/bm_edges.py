# (2026-12-05, the Marijuana Wallpaper) building-material inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Which building materials have an edge albedo whose content differs from their side albedo. Read only.
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def rel(b, f):
    o = struct.unpack_from("<i", b, f)[0]
    return (f + o if o else -1), u32(b, f + 4)
r = resource_at([i for i in range(n) if key(i)[1] == 0xbea8708a][0])
pp, pn = rel(r, 4 + 0x14); tp, tn = rel(r, 4 + 0x1c)
alb = {}
for i in range(pn):
    typ, off, size, par = struct.unpack_from("<IIII", r, pp + i * 16)
    m, o = divmod(off, 392)
    if typ or o >= 360: continue
    s, f = divmod(o, 60)
    if f == 0x0c: alb.setdefault(128 + m, {})[s] = r[tp + par * 0x60 + 8: tp + par * 0x60 + 24]
for m in sorted(alb):
    a = alb[m]
    print(m, "edge differs" if a.get(3) != a.get(0) else "edge = side", "| top", "differs" if a.get(1) != a.get(0) else "= side",
          "| bottom", "differs" if a.get(2) != a.get(0) else "= side", "| noise", "differs" if a.get(5) != a.get(0) else "= side")
