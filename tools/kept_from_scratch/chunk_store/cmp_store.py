import struct,collections,sys
def load(p):
    d=open(p,'rb').read(); d=d[:len(d)//84*84]
    R=list(struct.iter_unpack('<iiiIBBBB32s32s',d)); pos=collections.defaultdict(list)
    for r in R:
        k=r[8][8:12] if r[4]==0 else r[8][:1]
        pos[r[:3]].append((r[4],k.hex(),r[9][24:28].hex()))
    return R,pos
SR,S=load('EnshroudedServer/emf/mods/flamekit/fk_chunk_store_server.bin')
CR,C=load('common--Enshrouded/emf/mods/flamekit/fk_chunk_store_client.bin')
print('records server',len(SR),'client',len(CR))
print('positions server',len(S),'client',len(C),'both',len(set(S)&set(C)))
print('client f9',collections.Counter(r[4] for r in CR).most_common(6))
same=diff=0; ex=[]
for p in set(S)&set(C):
    if S[p][-1]==C[p][-1]: same+=1
    else:
        diff+=1
        if len(ex)<8: ex.append((p,S[p],C[p]))
print('last write same',same,'different',diff)
for e in ex: print(e)
cs=set(p[:3] for p in C); print('client chunks',len(set((p[0]//32,p[1]//32,p[2]//32) for p in C)))
