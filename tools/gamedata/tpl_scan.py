# (2026-12-13, research: rideable moving structures) lists the entity templates (TemplateResource 0x39768775) that have
# any of the given components, with the template's name and all its component hashes. Read only.
# usage: python3 -I tpl_scan.py <game> <kfc.py> <start> <count> <hash hex>...
import sys, struct
game, kfcpy, start, count = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
want = {int(h, 16) for h in sys.argv[5:]}
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
idx = [i for i in range(n) if key(i)[1] == 0x39768775 and key(i)[2] == 0]
print('templates', len(idx), file=sys.stderr)
for i in idx[start:start + count]:
    try: r = bytes(resource_at(i))
    except Exception: continue
    no, nl = struct.unpack_from('<iI', r, 0)
    name = r[no:no + nl].decode('latin1', 'replace') if 0 < no < len(r) and nl < 300 else '?'
    co, cn = struct.unpack_from('<iI', r, 16)
    base = 16 + co
    hs = []
    for k in range(min(cn, 400)):
        if base + k * 12 + 12 > len(r): break
        h, off, sz = struct.unpack_from('<IiI', r, base + k * 12)
        hs.append(h)
    hit = want & set(hs)
    if hit: print('%s\t%s\t%s' % (name, ','.join('%08x' % h for h in hit), ' '.join('%08x' % h for h in hs)))
