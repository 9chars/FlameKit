import sys, collections
from arr import make
from insts import load
import carols, carols2, carols3
names = sys.argv[1:]
I = load()
import carol_of_the_bells
songs = [(n, c.arrange) for n, c in carols.BATCH1 + carols.BATCH2 + carols2.BATCH3 + carols2.BATCH4 + carols3.BATCH5]
songs.append(('carol_of_the_bells', carol_of_the_bells.make))
for name, build in songs:
    if names and name not in names: continue
    S = build()
    drop = collections.Counter(inst for inst, b, d, p, v in S.ev if I[inst].pitched and I[inst].pick(p, v)[0] is None)
    S.render(name, I)
    print(name, 'notes', len(S.ev), 'dropped', dict(drop))
