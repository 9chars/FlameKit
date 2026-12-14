# (2026-12-13, a plain box model) the given Model resources (177394c7): their size, the names in them, and per material
# reference the 16 bytes after its RenderModelMaterial (20 B) as floats (the cairn block's: a bounding sphere x y z r).
# usage: python3 -I modelinfo.py <game> <kfc.py> <model guid>...
import sys, struct, re
game, kfcpy, gs = sys.argv[1], sys.argv[2], sys.argv[3:]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = {uuid.UUID(g).bytes_le: g for g in gs}
mats = {}
try:
    for l in open('mat_all.txt'):
        p = l.split(' | ')
        mats[uuid.UUID(l.split()[0]).bytes_le] = p[2].strip() if len(p) > 2 else ''
except OSError: pass
for i in range(n):
    g, t, part = key(i)
    if t != 0x177394c7 or g not in want: continue
    r = bytes(resource_at(i))
    names = [m.group().decode() for m in re.finditer(rb'[A-Za-z0-9_\-\.]{6,}', r)]
    print('%s %d B names %s' % (want[g], len(r), names))
    for k in range(len(r) - 15):
        if r[k:k + 16] in mats:
            f = struct.unpack_from('<4f', r, k + 20) if k + 36 <= len(r) else ()
            print('   material %s (%s) effect %d flags %02x then %s' % (uuid.UUID(bytes_le=r[k:k+16]), mats[r[k:k+16]], r[k+16], r[k+17], ' '.join('%.3f' % x for x in f)))
