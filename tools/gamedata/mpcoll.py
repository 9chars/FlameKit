# (2026-12-13, block cube research) the colliders of the templates with a given component (default MovingPlatform
# c45a5e1e): every box (BoxColliderData 88154c34: offset +0x8, halfSize +0x50) and other shapes by type hash, and
# whether the template has a ModelResource. usage: python3 -I mpcoll.py <game> <kfc.py> [component hash hex]
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
want = int(sys.argv[3], 16) if len(sys.argv) > 3 else 0xc45a5e1e
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
STATIC = (0xf9d29c45, 0x15850c96)
NAMES = {0x88154c34: 'box', 0x56f66d05: 'cylinder'}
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
    if want not in comps: continue
    no, nl = struct.unpack_from('<iI', r, 0)
    name = r[no:no + nl].decode('latin1', 'replace') if 0 < no < len(r) and nl < 300 else '?'
    out = []
    if 0x0e420682 in comps:
        at, sz = comps[0x0e420682]
        ao, an = struct.unpack_from('<iI', r, at)          # BlobArray<ColliderResourceData>
        arr = at + ao
        for j in range(min(an, 8)):
            crd = arr + j * 56
            do, dn = struct.unpack_from('<iI', r, crd)     # dataArray: BlobArray<BlobVariant<ColliderData>>
            va = crd + do
            for q in range(min(dn, 16)):
                v = va + q * 12
                th, vo, vs = struct.unpack_from('<IiI', r, v)
                cd = v + 4 + vo
                ox, oy, oz = struct.unpack_from('<fff', r, cd + 8)
                if th == 0x88154c34:
                    hx, hy, hz = struct.unpack_from('<fff', r, cd + 0x50)
                    out.append('box half %.2f %.2f %.2f at %.2f %.2f %.2f' % (hx, hy, hz, ox, oy, oz))
                else:
                    out.append('%s at %.2f %.2f %.2f' % (NAMES.get(th, '%08x' % th), ox, oy, oz))
    kind = 'dynamic' if 0xb1f95d4b in comps else ('static' if any(h in comps for h in STATIC) else 'other')
    print('%s\t%s\tmodel %s\t%s\t%d comps\t%s' % (uuid.UUID(bytes_le=g), name, 'yes' if 0x192b2ed8 in comps else 'no', kind, len(comps), '; '.join(out)))
