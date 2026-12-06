# (2026-12-05, the Marijuana Wallpaper) building-material inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Lists the game's building materials' six texture sets (side, top, bottom, edge, edgeTop, noise): per set the
# texture each map uses (by its debug name), from BuildingMaterialBlendingResource (type bea8708a). Read only.
# usage: python3 sets.py <game folder> <kfc.py>
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def rel(b, f):
    o = struct.unpack_from("<i", b, f)[0]
    return (f + o if o else -1), u32(b, f + 4)
idx = [i for i in range(n) if key(i)[1] == 0xbea8708a]
print("resources of the type:", idx)
r = resource_at(idx[0])
layers = u32(r, 0)
B = 4
dp, dn = rel(r, B + 0xc)
pp, pn = rel(r, B + 0x14)
tp, tn = rel(r, B + 0x1c)
print("layers", layers, "data", dn, "patch points", pn, "textures", tn)
def tname(i):
    if i >= tn: return "?"
    a, l = rel(r, tp + i * 0x60 + 0x50)
    w = struct.unpack_from("<H", r, tp + i * 0x60)[0]
    return r[a:a + l].decode("latin1") + " (%d)" % w if a >= 0 else "?"
# per material and set: field -> texture index (from the patch points)
SETS = ["side", "top", "bottom", "edge", "edgeTop", "noise"]
FIELDS = {0x00: "emissive", 0x0c: "albedo", 0x10: "metallic", 0x14: "roughness", 0x18: "reflectance", 0x1c: "normal", 0x20: "height", 0x24: "ao"}
mat = {}
for i in range(pn):
    typ, off, size, par = struct.unpack_from("<IIII", r, pp + i * 16)
    if typ != 0: continue
    m, o = divmod(off, 392)
    if o >= 360: continue
    s, f = divmod(o, 60)
    mat.setdefault(m, {}).setdefault(SETS[s], {})[FIELDS.get(f, hex(f))] = par
only = sys.argv[3:] if len(sys.argv) > 3 else None
for m in sorted(mat):
    sets = mat[m]
    alb = {s: sets.get(s, {}).get("albedo") for s in SETS}
    differ = len(set(v for v in alb.values() if v is not None)) > 1
    print("material %d%s" % (128 + m, "  [sets differ]" if differ else ""))
    for s in SETS:
        if s in sets:
            print("   %-8s albedo %s | normal %s" % (s, tname(sets[s].get("albedo", 10**9)), tname(sets[s].get("normal", 10**9))))
    tail = r[dp + m * 392 + 360: dp + m * 392 + 392]
    print("   tail", struct.unpack("<8f", tail))
