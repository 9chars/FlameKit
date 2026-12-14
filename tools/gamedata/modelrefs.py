# (2026-12-13, block textures) every Model resource (177394c7) that names one of the given material GUIDs: the model's
# GUID, size, and where. Read in .kfc_resources order (fast). usage: python3 -I modelrefs.py <game> <kfc.py> <guid>...
import sys, struct
game, kfcpy, gs = sys.argv[1], sys.argv[2], sys.argv[3:]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = {uuid.UUID(g).bytes_le: g for g in gs}
todo = []
for i in range(n):
    g, t, part = key(i)
    if t == 0x177394c7:
        todo.append((struct.unpack_from("<I", d, res_vals + i * 8)[0], i, g))
todo.sort()
print(len(todo), 'models')
for _, i, g in todo:
    r = bytes(resource_at(i))
    for w, name in want.items():
        at = r.find(w)
        if at >= 0:
            print('%s (%d B) names %s at +0x%x' % (uuid.UUID(bytes_le=g), len(r), name, at))
