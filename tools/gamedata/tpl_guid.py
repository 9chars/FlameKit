# (2026-12-13, moving cubes test) the GUIDs of the entity templates whose name contains any given text. Read only.
# usage: python3 -I tpl_guid.py <game> <kfc.py> <text>...
import sys, struct, uuid
game, kfcpy = sys.argv[1], sys.argv[2]
want = sys.argv[3:]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
for i in range(n):
    g, t, part = key(i)
    if t != 0x39768775 or part != 0: continue
    try: r = bytes(resource_at(i))
    except Exception: continue
    no, nl = struct.unpack_from('<iI', r, 0)
    name = r[no:no + nl].decode('latin1', 'replace') if 0 < no < len(r) and nl < 300 else '?'
    if any(w in name for w in want):
        gb = bytes(g) if not isinstance(g, (bytes, bytearray)) else g
        print('%s\t%s' % (name, uuid.UUID(bytes_le=bytes(gb[:16]))))
