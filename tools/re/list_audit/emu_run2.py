exec(open('/tmp/re/emu.py').read())
EXT=0x20080000; FAKEALLOC=0x20090000
def hdr(L): return struct.unpack('<5Q',bytes(mu.mem_read(L,0x28)))
def trial(f,style,C):
    def setup(L,alloc=0):
        data = L+0x28 if style=='inline' else EXT
        mu.mem_write(L,struct.pack('<5Q',data,C,C,0,alloc))
        mu.mem_write(data,bytes(range(256))*16)
    REQ[0]=2*C
    e=run(f,lambda L:setup(L),1); h=hdr(0x20000000)
    okP= e['ret']==0 and not e['allocs'] and not e['frees'] and not e['fatal'] and h==((0x20000028 if style=='inline' else EXT),C,C,0,0)
    e=run(f,lambda L:setup(L),0); okF=e['fatal']
    e=run(f,lambda L:setup(L,FAKEALLOC|1),0); h=hdr(0x20000000)
    first=bytes(mu.mem_read(h[0],8)) if h[0] else b''
    okA= e['ret']==1 and len(e['allocs'])==1 and not e['fatal'] and h[1]==C and h[2]==2*C and first==bytes(range(8))
    frees=e['frees']
    return okP,okF,okA,frees,e['err']
info2={}
bad=pickle.load(open('/tmp/re/emu_res.pkl','rb'))
res={}
for f,v in sorted(info.items()):
    best=None
    Ns=[v['N']] if v['N'] else []
    for C in Ns+[16,64,256]:
        if C>1<<20: continue
        for style in ('inline','external'):
            try: r=trial(f,style,C)
            except Exception as ex: r=(False,False,False,[],str(ex))
            if r[0] and r[1] and r[2]: best=(style,C,r); break
        if best: break
    res[f]=best
pickle.dump(res,open('/tmp/re/emu_res2.pkl','wb'))
ok=[f for f in res if res[f]]
print('pass',len(ok),'fail',len(res)-len(ok))
print(collections.Counter(res[f][0] for f in ok))
print('frees in armed grow:',collections.Counter((res[f][0],tuple(res[f][2][3])) for f in ok).most_common(6))
print([hex(f) for f in res if not res[f]])
