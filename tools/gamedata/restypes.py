# (2026-12-13, block cube research) counts the game's resources by type hash and lists those of the given types
# (name if the resource starts with a name string). usage: python3 -I restypes.py <game> <kfc.py> <type hex>...
import sys, struct, collections
game, kfcpy = sys.argv[1], sys.argv[2]
want = {int(h, 16) for h in sys.argv[3:]}
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
cnt = collections.Counter(key(i)[1] for i in range(n))
for t in want: print('type %08x: %d resources' % (t, cnt.get(t, 0)))
for i in range(n):
    g, t, part = key(i)
    if t in want:
        print('%08x part %d guid %s size %d' % (t, part, uuid.UUID(bytes_le=g), struct.unpack_from('<II', d, res_vals + i * 8)[1]))
