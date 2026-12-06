# (2026-12-05, the Marijuana Wallpaper) patch points + feedback lists inspector; usage at the top.
# Patch points of building materials: offset in the material, size, type, parameter; and the feedback lists. Read only.
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]; mats = [int(a) for a in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def rel(b, f):
    o = struct.unpack_from("<i", b, f)[0]
    return (f + o if o else -1), u32(b, f + 4)
r = resource_at([i for i in range(n) if key(i)[1] == 0xbea8708a][0])
pp, pn = rel(r, 4 + 0x14); tp, tn = rel(r, 4 + 0x1c); fp, fn = rel(r, 4 + 0x24)
for m in mats:
    print("material", m)
    for i in range(pn):
        typ, off, size, par = struct.unpack_from("<IIII", r, pp + i * 16)
        if off // 392 == m - 128:
            extra = ""
            if typ == 0: extra = "fmt %d" % r[tp + par * 0x60 + 5]
            else:
                a, c = rel(r, fp + par * 8); extra = "list %s" % [u32(r, a + 4 * q) for q in range(c)]
            print("   +0x%03x size %d type %d par %d %s" % (off % 392, size, typ, par, extra))
