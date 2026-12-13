# (2026-12-13, sliding block textures) the SPIR-V shader modules in a .dat: each one's place, length (its instructions
# walked), entry points and the names in it (OpName, OpMemberName, OpString, OpEntryPoint). usage:
# python3 -I spv_index.py <file.dat> <out index.txt> [<out folder for modules matching a word>] [word...]
import sys, struct, os
f, out = sys.argv[1], sys.argv[2]
dump = sys.argv[3] if len(sys.argv) > 3 else None
words = [w.lower() for w in sys.argv[4:]]
data = open(f, 'rb').read()
MAG = b'\x03\x02\x23\x07'
def lit(ws):
    b = b''.join(struct.pack('<I', w) for w in ws)
    return b.split(b'\0')[0].decode('latin1', 'replace')
p = data.find(MAG); n = 0
with open(out, 'w') as o:
    while p >= 0:
        if p + 20 > len(data): break
        bound = struct.unpack_from('<I', data, p + 12)[0]
        q = p + 20; names = []; eps = []
        ok = True
        while q + 4 <= len(data):
            w = struct.unpack_from('<I', data, q)[0]
            wc, op = w >> 16, w & 0xffff
            if wc == 0 or op > 6000 or q + wc * 4 > len(data): break
            ins = struct.unpack_from('<%dI' % wc, data, q)
            if op == 5 and wc > 2: names.append(lit(ins[2:]))            # OpName
            elif op == 6 and wc > 3: names.append(lit(ins[3:]))          # OpMemberName
            elif op == 7 and wc > 2: names.append(lit(ins[2:]))          # OpString
            elif op == 15 and wc > 3: eps.append(lit(ins[3:]))           # OpEntryPoint
            q += wc * 4
            nxt = data.find(MAG, q, q + 4)
            if nxt == q: break
        size = q - p
        allnames = ' '.join(sorted(set(x for x in names if x)))
        o.write('%d\t%d\t%s\t%s\n' % (p, size, ','.join(eps), allnames[:4000]))
        if dump and words and any(w in allnames.lower() for w in words):
            open(os.path.join(dump, 'spv_%d.spv' % p), 'wb').write(data[p:q])
        n += 1
        p = data.find(MAG, q)
print('modules', n)
