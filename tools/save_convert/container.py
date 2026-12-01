import struct,sys
sys.path.insert(0,'/tmp')
from xxh3 import xxh3_64
def read(d):
    n=struct.unpack_from('<I',d,44)[0]
    s=None
    for k in range(len(d)-n*20-8, 0x30, -1):
        a,b,off,sz,h=struct.unpack_from('<5I',d,k)
        if off==0x30 and a==n*20 and b<32: s=k; break
    ents=[list(struct.unpack_from('<5I',d,s+20*i)) for i in range(n)]
    names_start=s+20*n
    nameoffs=[s+20*i+e[0]-names_start for i,e in enumerate(ents)]
    recs=[d[e[2]:e[2]+e[3]] for e in ents]
    return dict(hdr=bytearray(d[:0x30]), ents=ents, nameoffs=nameoffs, names=d[names_start:], recs=recs, n=n)
def name(c,i):
    o=c['nameoffs'][i]; return c['names'][o:o+c['ents'][i][1]].decode()
def write(c):
    out=bytearray(c['hdr']); offs=[]
    for r in c['recs']: offs.append(len(out)); out+=r
    while len(out)%16: out.append(0)
    idx=len(out); n=c['n']; names_start=idx+20*n
    for i,(e,r) in enumerate(zip(c['ents'],c['recs'])):
        out+=struct.pack('<5I', names_start+c['nameoffs'][i]-(idx+20*i), e[1], offs[i], len(r), xxh3_64(r)&0xffffffff)
    out+=c['names']
    struct.pack_into('<I',out,8,len(out)); struct.pack_into('<I',out,40,idx-40)
    return bytes(out)
