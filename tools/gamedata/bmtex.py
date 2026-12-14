# (2026-12-13, block textures) the building drawing table's textures (BuildingMaterialBlendingResource bea8708a,
# renderingDataBlock +4: textures BlobArray +0x1c of 96 B RenderStreamedTexture): index, size, levels, format, name.
# usage: python3 -I bmtex.py <game> <kfc.py> [name filter]
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
flt = sys.argv[3].lower() if len(sys.argv) > 3 else ''
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
def blob(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return at + o, c
def string(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return r[at + o:at + o + c].decode('latin1', 'replace')
for i in range(n):
    g, t, part = key(i)
    if t != 0xbea8708a: continue
    r = bytes(resource_at(i))
    rb = 4
    ta, tn = blob(r, rb + 0x1c)
    print('table %s: %d textures' % (uuid.UUID(bytes_le=g), tn))
    for k in range(tn):
        tx = ta + k * 96
        w, h, lv, fmt = struct.unpack_from('<HHBB', r, tx)
        nm = string(r, tx + 0x50)
        if flt in nm.lower(): print(k, w, h, lv, fmt, r[tx+8:tx+40].hex(), nm)
