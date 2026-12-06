# (2026-12-05, the Marijuana Wallpaper) item GUID finder; usage at the top. kfc.py: tools/gamedata/kfc.py
# Finds ItemInfo resources (type b5ce8765) whose id (FNV-1a 32 of the GUID's bytes, as item_names_*.txt) is given. Read only.
import sys, uuid
game, kfcpy = sys.argv[1], sys.argv[2]; want = {int(a, 16) for a in sys.argv[3:]}
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
def fnv(b):
    h = 0x811c9dc5
    for x in b: h = ((h ^ x) * 0x01000193) & 0xffffffff
    return h
for i in range(n):
    g, t, part = key(i)
    if t == 0xb5ce8765 and part == 0 and fnv(g) in want:
        print("%08x" % fnv(g), uuid.UUID(bytes_le=g))
