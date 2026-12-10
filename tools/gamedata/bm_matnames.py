# (2026-12-10, the Victorian Gold Wallpaper) material number -> the block items that place it (debug names). Read only.
# usage: python3 -I bm_matnames.py <game folder> <kfc.py> <item_names_*.txt>
import sys, uuid
game, kfcpy, names_txt = sys.argv[1], sys.argv[2], sys.argv[3]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
W = bytes([0xdb,0xea,0x9f,0x50,0x60,0x4c,0x5f,0x42,0x9c,0x7c,0xde,0xee,0xfd,0x9b,0x69,0x20])
mats = {}
for i in range(n):
    g, t, part = key(i)
    if t == 0x75f48072 and part == 0 and g == W:
        w = resource_at(i)
        for m in range(128, 214):
            mats[bytes(w[0x1c + m * 16: 0x1c + m * 16 + 16])] = m
        break
def fnv(b):
    h = 0x811c9dc5
    for x in b: h = ((h ^ x) * 0x01000193) & 0xffffffff
    return h
names = {}
for line in open(names_txt, encoding='latin1'):
    p = line.split('\t')
    if len(p) >= 2: names[int(p[0], 16)] = p[1]
out = {}
for i in range(n):
    g, t, part = key(i)
    if t != 0xb5ce8765: continue
    try: r = resource_at(i)
    except Exception: continue
    r = bytes(r)
    for mg, m in mats.items():
        if mg in r:
            out.setdefault(m, []).append(names.get(fnv(g), str(uuid.UUID(bytes_le=g))))
for m in sorted(out): print(m, ' | '.join(sorted(set(out[m]))[:4]))
