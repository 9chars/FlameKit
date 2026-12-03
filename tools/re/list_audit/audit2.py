exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import pickle, collections
calls,jmps,leas=pickle.load(open('/tmp/re/xref.pkl','rb'))
out_e,in_e,anch=pickle.load(open('/tmp/re/cg.pkl','rb'))
info=pickle.load(open('/tmp/re/ginfo2.pkl','rb')); res=pickle.load(open('/tmp/re/emu_res2.pkl','rb'))
small=pickle.load(open('/tmp/re/small.pkl','rb'))
B=0x140000000
A={k:v for k,v in anch.items()}
A.update({'recent insert':0x140412410,'recent2':0x140412d60})
aset=set(A.values()); aname={v:k for k,v in A.items()}
def closure(f,down=2,up=1):
    seen={f}; frontier={f}
    for _ in range(down):
        nf=set()
        for x in frontier: nf|=out_e.get(x,set())
        nf-=seen; seen|=nf; frontier=nf
    ups={f}
    frontier={f}
    for _ in range(up):
        nf=set()
        for x in frontier: nf|=in_e.get(x,set())
        nf-=ups; ups|=nf; frontier=nf
    # callees of the callers too (siblings) one level
    sib=set()
    for u in ups: sib|=out_e.get(u,set())
    return seen|ups|sib
def hits(f):
    c=closure(f)
    return sorted(aname[x] for x in c&aset)
kind={f:('inline' if res.get(f) and not res[f][2][3] else 'outside' if res.get(f) else 'builtin') for f in info}
# known positives
print('MRU sites:',[(hex(l),hex(fn) if fn else None,hits(fn) if fn else None) for l,fn in info[0x140304120]['inits']])
print('on hand sites (24x64 0x14015f910):',[(hex(l),hits(fn) if fn else None) for l,fn in info[0x14015f910]['inits']][:6])
print('pool copy 64:',hits(primary(0x1403cca80)))
pickle.dump(None,open('/tmp/re/audit2.pkl','wb'))
