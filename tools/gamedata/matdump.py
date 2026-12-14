# (2026-12-13, block textures on the cube model) a RenderMaterialResource (aee1894b): effect, flags, data size, every
# image {dataOffset, texture {width, height, levels, format, content (32 B), debugName}}. usage:
# python3 -I matdump.py <game> <kfc.py> <material guid>
import sys, struct
game, kfcpy, gs = sys.argv[1], sys.argv[2], sys.argv[3]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = uuid.UUID(gs).bytes_le
def blob(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return at + o, c
def string(r, at):
    o, c = struct.unpack_from('<iI', r, at)
    return r[at + o:at + o + c].decode('latin1', 'replace')
for i in range(n):
    g, t, part = key(i)
    if g != want or t != 0xaee1894b: continue
    r = bytes(resource_at(i))
    eff, flags = r[0], r[1]
    da, dn = blob(r, 4)
    ia, inn = blob(r, 0x10)
    print('material %s: effect %d flags %02x data %d B, %d images, debug name %r' % (gs, eff, flags, dn, inn, string(r, 0x20)))
    for k in range(inn):
        im = ia + k * 96
        doff = struct.unpack_from('<I', r, im)[0]
        tx = im + 8
        w, h, lv, fmt = struct.unpack_from('<HHBB', r, tx)
        content = r[tx + 8:tx + 40].hex()
        print('  image %d: dataOffset %d %dx%d levels %d format %d content %s name %r' % (k, doff, w, h, lv, fmt, content, string(r, tx + 0x50)))
