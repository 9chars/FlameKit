# (2026-12-05, the Marijuana Wallpaper) building-material inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Prints the non-texture numbers of building materials' 392 B drawing data (per set 60 B: the texture slots and the rest;
# then the 32 B after the sets), side by side. Read only.
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]; mats = [int(a) for a in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def rel(b, f):
    o = struct.unpack_from("<i", b, f)[0]
    return (f + o if o else -1), u32(b, f + 4)
r = resource_at([i for i in range(n) if key(i)[1] == 0xbea8708a][0])
dp, dn = rel(r, 4 + 0xc)
pp, pn = rel(r, 4 + 0x14)
patched = set()
for i in range(pn):
    typ, off, size, par = struct.unpack_from("<IIII", r, pp + i * 16)
    patched.update(range(off, off + 4))
SETS = ["side", "top", "bottom", "edge", "edgeTop", "noise", "tail", "tail"]
for o in range(0, 392, 4):
    vals = []
    for m in mats:
        at = dp + (m - 128) * 392 + o
        if at in patched: vals.append("tex"); continue
        u = u32(r, at); f = struct.unpack_from("<f", r, at)[0]
        vals.append(("%.4g" % f) if 1e-6 < abs(f) < 1e7 else hex(u))
    if len(set(vals)) > 1 or any(v != "tex" and v != "0x0" for v in vals):
        print("%-8s +0x%02x  %s" % (SETS[o // 60], o % 60 if o < 360 else o - 360, "  ".join("%12s" % v for v in vals)))
