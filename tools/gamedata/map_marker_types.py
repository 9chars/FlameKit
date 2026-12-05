# (2026-12-05) the game's map marker type list (keen::MapMarkerType): every type's id, flags, icon texture, display size.
# Usage: python3 map_marker_types.py "<game folder>" [resource index, 40690 on build 1313305] (icons.csv next to it names the icons)
# The MapMarkerType list (resource 40690, game build 1313305): 49 entries of 80 bytes at 0x2dc; every entry's id, flags,
# icon texture guid, display size; each icon texture's resource found by its guid and its first bytes shown.
import sys, struct, os, uuid
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kfc
r = kfc.resource_at(int(sys.argv[2]) if len(sys.argv) > 2 else 40690)
o1, c1 = struct.unpack_from("<II", r, 0x10)
base = 0x10 + o1
res_keys, n = kfc.place(10)
by_guid = {}
for i in range(n):
    g, t1, t2 = kfc.key(i)
    by_guid.setdefault(g, []).append((i, t1, t2))
names = {}
csv = os.path.join(os.path.dirname(os.path.abspath(__file__)), "icons.csv")
if os.path.exists(csv):
    for line in open(csv):
        p = line.strip().split(",")
        if len(p) > 2: names[p[0]] = (p[2], p[9:13])
for k in range(c1):
    e = r[base + k * 80: base + k * 80 + 80]
    mid, = struct.unpack_from("<I", e, 16)
    icon = uuid.UUID(bytes_le=e[28:44]) if e[28:44] != bytes(16) else None
    muted = uuid.UUID(bytes_le=e[44:60]) if e[44:60] != bytes(16) else None
    size, = struct.unpack_from("<f", e, 60)
    fl = e[20:28].hex()
    nm = names.get(str(icon), ("?", []))
    rs = by_guid.get(e[28:44], [])
    print(k, mid, "flags", fl, "size %.0f" % size, "icon", icon, nm[0], nm[1], "res", [(i, "%08x" % t1) for i, t1, t2 in rs][:2])
