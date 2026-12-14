# (2026-12-13, cube looks) a RenderMaterialResource's data block as floats (and hex), its dataTypeSignature, flags,
# image data offsets. usage: python3 -I matdata.py <game> <kfc.py> <material guid>...
import sys, struct
game, kfcpy, gs = sys.argv[1], sys.argv[2], sys.argv[3:]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = {uuid.UUID(g).bytes_le: g for g in gs}
for i in range(n):
    g, t, part = key(i)
    if t != 0xaee1894b or g not in want: continue
    r = bytes(resource_at(i))
    o, dn = struct.unpack_from('<iI', r, 4); da = 4 + o
    sig = struct.unpack_from('<I', r, 12)[0]
    io, inn = struct.unpack_from('<iI', r, 0x10); ia = 0x10 + io
    fo, fn = struct.unpack_from('<iI', r, 0x18)
    print(want[g], 'effect', r[0], 'flags %02x' % r[1], 'sig %08x' % sig, 'images', [struct.unpack_from('<I', r, ia + k * 96)[0] for k in range(inn)], 'feedbacks', fn)
    data = r[da:da + dn]
    for k in range(0, dn, 16):
        ch = data[k:k + 16]
        fl = struct.unpack_from('<%df' % (len(ch) // 4), ch)
        print('  +%3d %s | %s' % (k, ch.hex(' '), ' '.join('%.4g' % x for x in fl)))
