# (2026-12-13, block textures on the cube model) every RenderMaterialResource (aee1894b) in one line:
# guid effect flags datasize | image formats | material debug name | first image name. usage:
# python3 -I matall.py <game> <kfc.py>  (writes to stdout; resources read in .kfc_resources order)
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
def blob(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return at + o, c
def string(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return r[at + o:at + o + c].decode('latin1', 'replace')
todo = []
for i in range(n):
    g, t, part = key(i)
    if t == 0xaee1894b:
        todo.append((struct.unpack_from("<I", d, res_vals + i * 8)[0], i, g))
todo.sort()
for _, i, g in todo:
    r = bytes(resource_at(i))
    da, dn = blob(r, 4)
    ia, inn = blob(r, 0x10)
    fm, names = [], []
    for k in range(inn):
        tx = ia + k * 96 + 8
        w, h, lv, fmt = struct.unpack_from('<HHBB', r, tx)
        fm.append('%d@%d:%d' % (fmt, struct.unpack_from('<I', r, ia + k * 96)[0], w))
        names.append(string(r, tx + 0x50))
    print('%s e%d f%02x d%d | %s | %s | %s' % (uuid.UUID(bytes_le=g), r[0], r[1], dn, ' '.join(fm), string(r, 0x20), ' ; '.join(names)))
