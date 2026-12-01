# Converts a pre-1313305 world save (bases stored 1.5x: 240 m / 60 m) to normal-size bases (160 m / 40 m), exactly as
# the new game would save them itself (checked byte for byte against the game's own 160 m saves, 2026-12-01).
# Usage: python3 convert.py <in world0.ksd> <out .ksd>
import sys, struct, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from conv import convert_record
from container import read, write, name
d = open(sys.argv[1], 'rb').read(); c = read(d)
for i in range(c['n']):
    nm = name(c, i); r = c['recs'][i]
    if not nm.startswith('base') or len(r) < 62: continue
    box = struct.unpack_from('<6I', r, 30); w = box[3] - box[0]
    sh = {480: 80, 120: 20}.get(w)
    if sh is None: print(nm, w, 'kept'); continue
    c['recs'][i] = convert_record(r, sh); print(nm, w, '->', w - 2 * sh)
out = write(c); open(sys.argv[2], 'wb').write(out); print('written', len(out))
