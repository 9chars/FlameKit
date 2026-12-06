# (2026-12-05, the Marijuana Wallpaper) resource inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# For ItemInfo resources: every 16-byte run that is the key of another resource (its type), by offset. Read only.
import sys, uuid
game, kfcpy = sys.argv[1], sys.argv[2]; items = [uuid.UUID(a).bytes_le for a in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
keys = {}
for i in range(n):
    g, t, part = key(i)
    keys.setdefault(g, set()).add(t)
for it in items:
    i = [i for i in range(n) if key(i)[0] == it and key(i)[1] == 0xb5ce8765][0]
    r = resource_at(i)
    print("item", uuid.UUID(bytes_le=it), len(r), "B")
    for o in range(0, len(r) - 15):
        g = r[o:o + 16]
        if g in keys and g != it:
            print("   +0x%03x %s types %s" % (o, uuid.UUID(bytes_le=g), " ".join("%08x" % t for t in keys[g])))
