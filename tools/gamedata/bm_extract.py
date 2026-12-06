# (2026-12-05, the Marijuana Wallpaper) building-material inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Extracts the largest mip of chosen building-material textures (raw BC bytes) to look at. Read only.
# usage: python3 extract.py <game folder> <kfc.py> <out dir> <material> [<material> ...]
import sys, struct, os
game, kfcpy, out = sys.argv[1], sys.argv[2], sys.argv[3]
mats = [int(a) for a in sys.argv[4:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def rel(b, f):
    o = struct.unpack_from("<i", b, f)[0]
    return (f + o if o else -1), u32(b, f + 4)
r = resource_at([i for i in range(n) if key(i)[1] == 0xbea8708a][0])
pp, pn = rel(r, 4 + 0x14); tp, tn = rel(r, 4 + 0x1c)
ck, cn = place(7); cv, _ = place(8)
index = {d[ck + i * 16: ck + i * 16 + 16]: i for i in range(cn)}
SETS = ["side", "top", "bottom", "edge", "edgeTop", "noise"]
FIELDS = {0x0c: "albedo", 0x1c: "normal", 0x20: "height", 0x14: "roughness", 0x24: "ao"}
done = set()
for i in range(pn):
    typ, off, size, par = struct.unpack_from("<IIII", r, pp + i * 16)
    m, o = divmod(off, 392)
    if typ != 0 or 128 + m not in mats or o >= 360: continue
    s, f = divmod(o, 60)
    if f not in FIELDS or (m, par) in done: continue
    done.add((m, par))
    t = tp + par * 0x60
    w, h = struct.unpack_from("<HH", r, t); fmt = r[t + 5]; k = r[t + 8: t + 24]
    j = index.get(k)
    if j is None: print("no content", 128 + m, SETS[s], FIELDS[f]); continue
    loc = struct.unpack_from("<Q", d, cv + j * 16)[0]
    file, at = loc >> 48, loc & ((1 << 48) - 1)
    bb = 8 if fmt in (131, 132, 138, 139) else 16
    nbytes = max(1, w // 4) * max(1, h // 4) * bb
    with open(os.path.join(game, "enshrouded_%03d.dat" % file), "rb") as fh:
        fh.seek(at); raw = fh.read(nbytes)
    name = "m%d_%s_%s_f%d_%d.bin" % (128 + m, SETS[s], FIELDS[f], fmt, w)
    open(os.path.join(out, name), "wb").write(raw)
    print(name, len(raw))
