# (2026-12-13, block textures on the cube model) every resource (all parts) with the given GUID: type, part, size, and
# the GUIDs inside it that are resources too (their types). usage: python3 -I resdump.py <game> <kfc.py> <guid>
import sys, struct
game, kfcpy, gs = sys.argv[1], sys.argv[2], sys.argv[3]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = uuid.UUID(gs).bytes_le
types_of = {}
for i in range(n):
    g, t, part = key(i)
    types_of.setdefault(g, set()).add(t)
for i in range(n):
    g, t, part = key(i)
    if g != want: continue
    r = bytes(resource_at(i))
    print('resource type %08x part %d size %d' % (t, part, len(r)))
    seen = set()
    for p in range(0, len(r) - 15):
        cand = r[p:p + 16]
        if cand in types_of and cand != want and cand not in seen:
            seen.add(cand)
            print('   at +0x%x: %s types %s' % (p, uuid.UUID(bytes_le=cand), ' '.join('%08x' % x for x in sorted(types_of[cand]))))
