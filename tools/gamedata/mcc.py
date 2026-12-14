# (2026-12-14, for Genesis's scale) the templates with a MovementColliderConfig (0x82255e68): width, height, step
# heights (metres). usage: python3 -I mcc.py <game> <kfc.py>   (1_Player: 1.00 x 2.00 m, steps 0.90 / 0.51 m)
import sys, struct, uuid
game, kfcpy = sys.argv[1], sys.argv[2]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
rows = []
for i in range(n):
    g, t, part = key(i)
    if t != 0x39768775 or part != 0: continue
    r = bytes(resource_at(i))
    co, cn = struct.unpack_from('<iI', r, 16)
    base = 16 + co
    comps = {}
    for k in range(min(cn, 400)):
        h, off, sz = struct.unpack_from('<IiI', r, base + k * 12)
        comps[h] = (base + k * 12 + 4 + off, sz)
    if 0x82255e68 not in comps: continue
    at, sz = comps[0x82255e68]
    w, h, sv, sp = struct.unpack_from('<ffff', r, at)
    no, nl = struct.unpack_from('<iI', r, 0)
    name = r[no:no + nl].decode('latin1', 'replace') if 0 < no < len(r) and nl < 300 else '?'
    rows.append((name, w, h, sv, sp, str(uuid.UUID(bytes_le=g))))
print(len(rows), 'templates')
for r in sorted(rows):
    print('%-60s width %.2f height %.2f step(voxels) %.2f step(props) %.2f %s' % r)
