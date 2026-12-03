import struct,collections
F='<iiiIBBBB32s32s4xQQ'; n=struct.calcsize(F)
def load(p):
    d=open(p,'rb').read(); print(p[-30:],len(d)%n); d=d[:len(d)//n*n]; return list(struct.iter_unpack(F,d))
def box(r):
    x=r[0]
    return 'BIG' if 7136<=x<=7647 else ('small1' if 5759<=x<=5879 else 'small2')
for name,p in [('server','EnshroudedServer/emf/mods/flamekit/fk_chunk_store_server.bin'),('client','common--Enshrouded/emf/mods/flamekit/fk_chunk_store_client.bin')]:
    R=load(p); print('==',name,len(R))
    for b in ['BIG','small1','small2']:
        rr=[r for r in R if box(r)==b]
        conts=collections.Counter(r[10] for r in rr)
        print(b,len(rr),'containers',len(conts),[(hex(k),v) for k,v in conts.most_common(5)])
        print('   ',collections.Counter((hex(r[10]),hex(r[11]),'f9=0' if r[4]==0 else 'uni') for r in rr).most_common(8))
