# (2026-12-13, block cube research) every VoxelModelResource (type e53afbaf): size, isTerrain, filled cells, the cell
# byte values used. usage: python3 -I voxdump.py <game> <kfc.py>
import sys, struct, collections
game, kfcpy = sys.argv[1], sys.argv[2]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
for i in range(n):
    g, t, part = key(i)
    if t != 0xe53afbaf or part != 0: continue
    r = bytes(resource_at(i))
    sx, sy, sz, doff, dn, terr = struct.unpack_from('<IIIiII', r, 0)
    cells = r[12 + doff:12 + doff + dn]
    c = collections.Counter(cells)
    print('%s %dx%dx%d terrain %d cells %d filled %d values %s' % (uuid.UUID(bytes_le=g), sx, sy, sz, terr & 0xff, dn,
          sum(v for k, v in c.items() if k), ' '.join('%02x:%d' % kv for kv in sorted(c.items()))))
