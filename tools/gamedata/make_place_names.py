# Makes flamekit/core/place_names.lua: the English names (from the game's own texts in the player's game folder) of the
# tags in the server's map_places_server.txt. Same reading as flamekit_native.cpp Loca::load.
import struct, sys, os
game, places_file, out = sys.argv[1], sys.argv[2], sys.argv[3]
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
d = open(os.path.join(game, "enshrouded.kfc"), "rb").read()
assert u32(d, 0) == 0x3443464B
def place(i):
    f = 16 + i * 8
    return f + u32(d, f), u32(d, f + 4)
keys, kc = place(7); vals, vc = place(8)
KNOWN = (1733004, 3191761838, 3367547340, 3724958107)
FLAME = 4125307802
def read(i, n):
    at = u32(d, vals + i * 16); fi = d[vals + i * 16 + 6] | (d[vals + i * 16 + 7] << 8)
    with open(os.path.join(game, "enshrouded_%03u.dat" % fi), "rb") as f:
        f.seek(at); return f.read(n)
def find(b, first, count, id_):
    lo, hi = 0, count
    while lo < hi:
        mid = (lo + hi) // 2; row = first + mid * 24; at = u32(b, row)
        if at == id_:
            t = row + 4 + u32(b, row + 4); n = u32(b, row + 8)
            return b[t:t + n].decode("utf-8", "replace")
        if at < id_: lo = mid + 1
        else: hi = mid
    return None
blob = None
for i in range(kc):
    k = struct.unpack_from("<4I", d, keys + i * 16)
    if k == KNOWN:
        b = read(i, k[0])
        if find(b, u32(b, 0), u32(b, 4), FLAME) == "Flame Altar": blob = b
        break
assert blob, "the English list was not found"
first, count = u32(blob, 0), u32(blob, 4)
import re
tags = set()
for line in open(places_file):
    p = line.split()
    if len(p) >= 4: tags.add(int(p[3]))
names = {}
for t in sorted(tags):
    s = find(blob, first, count, t)
    if s:
        s = re.sub(r"<[^>]*>", "", s).strip()
        if s: names[t] = s
with open(out, "w", encoding="utf-8", newline="\n") as f:
    f.write("-- core/place_names.lua (0.15.489): the game's English names of the places on the map, by tag (FNV-1a 32 of the place's\n")
    f.write("-- LocaTag, as FlameKit Native writes it in map_places_server.txt). The dedicated server has no texts of its own, so they\n")
    f.write("-- come from here: made by claude_scratch/make_place_names.py from the game's own English texts (enshrouded.kfc / .dat,\n")
    f.write("-- game build 1287369) for the %d tags the server's map has (%d with a name).\n" % (len(tags), len(names)))
    f.write("return {\n")
    for t, s in sorted(names.items()):
        f.write('  [%d] = "%s",\n' % (t, s.replace("\\", "\\\\").replace('"', '\\"')))
    f.write("}\n")
print(len(tags), "tags,", len(names), "names")
