# (2026-12-03 audit) the placement colliders of the game's 4 m building pieces, straight from the data files:
#   python3 colliders.py <client game folder>
# ItemInfo (1313305): placementAABBmax +0x3e0, placementColliders +0x404 (BlobArray<ecs::ColliderResourceData>, 56 B each:
# dataArray (ColliderDataArray: a self-relative blob {offset, size}) +0, flags +8, ...). Prints each collider's bytes as
# float32 where they look like floats, so the shapes (box half sizes, offsets) can be read.
import struct, sys, uuid
G = sys.argv[1]
sys.argv = [sys.argv[0], G]
exec(open(__file__.replace('colliders.py', 'kfc.py')).read())

PIECES = {
    'Wall 4m': 'fa3f5fc2-ab7a-45bc-b5db-36dcb2fa91f6',
    'Window 4m': '1bd991dc-c7d4-4a55-b653-67fbd9ba0d0a',
    'Door 4m': '74cf7092-c244-49a4-87bf-7e95641037ba',
    'Stair 4m': 'f20cc07b-f140-491b-82be-ccd8a8672c4f',
    'Wall Roof 4m': '78d0b023-701f-41e3-9e45-3fda1e0745a7',
    'Wall Roof Inverted 4m': '22a185a9-4180-481a-8168-48091ec99aa6',
}
AABB_MAX, COLL = 0x3e0, 0x404
want = {uuid.UUID(g).bytes_le: name for name, g in PIECES.items()}
found = {}
for i in range(n):
    gb, t, part = key(i)
    if gb in want and part == 0:
        r = resource_at(i)
        if len(r) < 0x500 or r[4:20] != gb:
            continue
        found[want[gb]] = r
for name in PIECES:
    r = found.get(name)
    if r is None:
        print(name, 'NOT FOUND')
        continue
    mx = struct.unpack_from('<3f', r, AABB_MAX)
    co, cn = struct.unpack_from('<iI', r, COLL)
    base = COLL + co
    print('== %s: placementAABBmax %s, %d collider(s) at +0x%x, resource %d bytes' % (name, tuple(round(v, 3) for v in mx), cn, base, len(r)))
    blob = r[base:min(len(r), base + 0x240)]
    for row in range(0, len(blob), 16):
        chunk = blob[row:row + 16]
        fl = []
        for j in range(0, len(chunk) - 3, 4):
            (v,) = struct.unpack_from('<f', chunk, j)
            (u,) = struct.unpack_from('<I', chunk, j)
            fl.append('%8.3f' % v if (abs(v) < 1e5 and (abs(v) > 1e-4 or u == 0)) else '%8s' % ('#%x' % u))
        print('   +%03x %-48s %s' % (base + row, chunk.hex(' '), ' '.join(fl)))
