# (2026-12-13, sliding block textures) where the game's shaders are: every resource holding SPIR-V (magic 0x07230203)
# or DXBC/DXIL ('DXBC'), by resource type, counted; one decompression per chunk. usage: python3 -I spirv_scan.py <game> <kfc.py>
import sys, struct, collections, bisect
game, kfcpy = sys.argv[1], sys.argv[2]
c0, c1 = (int(sys.argv[3]), int(sys.argv[4])) if len(sys.argv) > 4 else (0, 1 << 30)
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
# resource spans in the unpacked stream
spans = []
for i in range(n):
    at, nb = struct.unpack_from('<II', d, res_vals + i * 8)
    spans.append((at, nb, i))
spans.sort()
starts = [s[0] for s in spans]
spv = struct.pack('<I', 0x07230203)
by_type = collections.Counter(); ex = {}
print('chunks', len(chunks), file=sys.stderr)
for c, (off, size, comp, start, nbytes) in enumerate(chunks):
    if c < c0 or c >= c1: continue
    data = unpack(c)
    for magic, kind in ((spv, 'spirv'), (b'DXBC', 'dxbc'), (b'DXIL', 'dxil')):
        p = data.find(magic)
        while p >= 0:
            g = start + p
            j = bisect.bisect_right(starts, g) - 1
            if j >= 0 and spans[j][0] <= g < spans[j][0] + spans[j][1]:
                i = spans[j][2]
                t = key(i)[1]
                by_type[(kind, t)] += 1
                ex.setdefault((kind, t), (uuid.UUID(bytes_le=key(i)[0]), spans[j][1]))
            p = data.find(magic, p + 4)
for k, v in by_type.most_common(20): print(k[0], '%08x' % k[1], v, 'e.g.', ex[k])
print('done chunks', c0, min(c1, len(chunks)))
