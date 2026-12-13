# (2026-12-13, the cube model) the ModelResource (192b2ed8) model GUID of each given template, in one pass.
# usage: python3 -I tplmodels.py <game> <kfc.py> <template guid>...
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
want = sys.argv[3:]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = {uuid.UUID(g).bytes_le: g for g in want}
for i in range(n):
    g, t, part = key(i)
    if t != 0x39768775 or part != 0 or g not in want: continue
    r = bytes(resource_at(i))
    no, nl = struct.unpack_from('<iI', r, 0)
    name = r[no:no + nl].decode('latin1', 'replace')
    co, cn = struct.unpack_from('<iI', r, 16)
    base = 16 + co
    for k in range(cn):
        h, off, sz = struct.unpack_from('<IiI', r, base + k * 12)
        if h == 0x192b2ed8:
            at = base + k * 12 + 4 + off
            print(want[g], name, 'model', uuid.UUID(bytes_le=r[at:at + 16]))
