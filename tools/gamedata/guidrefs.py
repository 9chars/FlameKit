# (2026-12-13, block cube research) every resource that holds one of the given GUIDs (its type, size, the template's
# name for templates). usage: python3 -I guidrefs.py <game> <kfc.py> <guid>...
import sys, struct
game, kfcpy = sys.argv[1], sys.argv[2]
want = [uuid.UUID(g).bytes_le for g in sys.argv[3:]] if False else sys.argv[3:]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
want = [uuid.UUID(g).bytes_le for g in want]
hits = 0
for i in range(n):
    g, t, part = key(i)
    try: r = bytes(resource_at(i))
    except Exception: continue
    for w in want:
        if w in r and g != w:
            hits += 1
            name = ''
            if t == 0x39768775 and part == 0:
                no, nl = struct.unpack_from('<iI', r, 0)
                name = r[no:no + nl].decode('latin1', 'replace') if 0 < no < len(r) and nl < 300 else '?'
            print('%s type %08x part %d size %d holds %s %s' % (uuid.UUID(bytes_le=g), t, part, len(r), uuid.UUID(bytes_le=w), name))
print('resources', n, 'hits', hits)
