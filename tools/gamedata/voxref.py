# (2026-12-13, block cube research) which templates (and which of their components) hold a VoxelModelResource
# (type e53afbaf) GUID. Also dumps each voxel model's header (size). usage: python3 -I voxref.py <game> <kfc.py>
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
vox = {}
for i in range(n):
    g, t, part = key(i)
    if t == 0xe53afbaf and part == 0:
        r = bytes(resource_at(i))
        sx, sy, sz = struct.unpack_from('<III', r, 0) if len(r) >= 12 else (0, 0, 0)
        vox[g] = (sx, sy, sz, len(r))
print('voxel models', len(vox))
for g, v in sorted(vox.items(), key=lambda x: x[1][3]): print('  vox', uuid.UUID(bytes_le=g), 'size %dx%dx%d' % v[:3], '%d bytes' % v[3])
for i in range(n):
    g, t, part = key(i)
    if t != 0x39768775 or part != 0: continue
    r = bytes(resource_at(i))
    hits = [vg for vg in vox if vg in r]
    if not hits: continue
    no, nl = struct.unpack_from('<iI', r, 0)
    name = r[no:no + nl].decode('latin1', 'replace') if 0 < no < len(r) and nl < 300 else '?'
    co, cn = struct.unpack_from('<iI', r, 16)
    base = 16 + co
    comps = []
    for k in range(min(cn, 400)):
        h, off, sz = struct.unpack_from('<IiI', r, base + k * 12)
        at = base + k * 12 + 4 + off
        for vg in hits:
            if r.find(vg, at, at + sz) >= 0: comps.append('%08x' % h)
    print('tpl', uuid.UUID(bytes_le=g), name, 'voxel model in', ','.join(sorted(set(comps))) or '(outside components)', [str(uuid.UUID(bytes_le=x)) for x in hits][:3])
