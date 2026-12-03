exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import pickle, collections
calls,jmps,leas=pickle.load(open('/tmp/re/xref.pkl','rb'))
info=pickle.load(open('/tmp/re/ginfo2.pkl','rb'))
def leaf_start(a):
    o=off(a); lim=o-0x80
    while o>lim:
        if d[o-1]==0xCC and (va_of(o)%16==0): return va_of(o)
        o-=1
    return None
def fn_of(a): return primary(a) or leaf_start(a)
for f,v in info.items():
    ws=set()
    for j in jmps.get(f,[]):
        p=fn_of(j)
        if p and p!=f and j-p<0x60: ws.add(p)
    v['wrappers']=sorted(ws)
    inits=[]
    for t in [f]+sorted(ws):
        for l in leas.get(t,[]):
            inits.append((l,fn_of(l)))
    v['inits']=inits
pickle.dump(info,open('/tmp/re/ginfo2.pkl','wb'))
c=collections.Counter((bool(v['wrappers']),bool(v['inits'])) for v in info.values())
print(c, sum(len(v['inits']) for v in info.values()))
inl=[v for v in info.values() if v['kind']=='inline']
print('inline types',len(inl),'init sites',sum(len(v['inits']) for v in inl))
ext=[v for v in info.values() if v['kind']=='external']
print('external types',len(ext),'init sites',sum(len(v['inits']) for v in ext))
