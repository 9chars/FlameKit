# (2026-12-13, cube looks) each building material number's side albedo texture in the game's drawing table
# (BuildingMaterialBlendingResource: renderingDataBlock +4 {data +0xc, patchPoints +0x14 (16 B {type, offset, size,
# texture index}), textures +0x1c (96 B)}; a material's 392 data bytes, side set first, albedo at +0x0c).
# usage: python3 -I bmside.py <game> <kfc.py>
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
for i in range(n):
    g, t, part = key(i)
    if t != 0xbea8708a: continue
    r = bytes(resource_at(i))
    layers = struct.unpack_from('<I', r, 0)[0]
    pa, pn = blob(r, 4 + 0x14)
    ta, tn = blob(r, 4 + 0x1c)
    side = {}
    for k in range(pn):
        ty, off, sz, ix = struct.unpack_from('<4I', r, pa + k * 16)
        if ty == 0 and off % 392 == 0x0c: side[off // 392] = ix
    for L in range(layers):
        ix = side.get(L)
        print(128 + L, string(r, ta + ix * 96 + 0x50) if ix is not None else '(none)')
