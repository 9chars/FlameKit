exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import pickle,collections
calls,jmps,leas=pickle.load(open('/tmp/re/xref.pkl','rb'))
info=pickle.load(open('/tmp/re/ginfo2.pkl','rb')); res=pickle.load(open('/tmp/re/emu_res2.pkl','rb'))
small=pickle.load(open('/tmp/re/small.pkl','rb'))
B=0x140000000
starts=set(base+b for b,e,u in _pd)
out_e=collections.defaultdict(set); in_e=collections.defaultdict(set)
for t,srcs in list(calls.items())+list(jmps.items()):
    if t not in starts: continue
    for s in srcs:
        p=primary(s)
        if p and p!=t: out_e[p].add(t); in_e[t].add(p)
anch_raw={'item map insert':0xee3daf,'item reg maps':0xee3fa7,'own bit':0xec37c0,'key lookup':0x10a8bf0,'loca':0x1245860,'unlock1':0xd7dd90,'unlock2':0xd7fa40,'unlock3':0xda80d0,'mat add':0x4112f0,'row fill':0xd2c4a0,'menu rows':0xc4defc,'inv add':0x417740,'inv remove':0x416640,'inv commit':0x415110,'inv txinit':0x41e420,'item icons':0xa55250,'recipe map':0xee70bc,'workshop map':0xee710c,'pool map':0xee8617,'shape map':0xee849e,'item by id':0xeb4fc0,'item category':0xeafca0,'last used':0x412340,'pool copy64':0x3cca80,'mat lists':0x40ea00,'onhand build':0x413ec0,'build menu':0xc3f210}
anch={k:primary(B+v) or B+v for k,v in anch_raw.items()}
def near(f,maxd=2):
    seen={f:0}; q=[f]; hit={}
    for d_ in range(maxd):
        nq=[]
        for x in q:
            for y in out_e[x]|in_e[x]:
                if y not in seen: seen[y]=d_+1; nq.append(y)
        q=nq
    for k,a in anch.items():
        if a in seen: hit[k]=seen[a]
    return hit
pickle.dump((dict(out_e),dict(in_e),anch),open('/tmp/re/cg.pkl','wb'))
kinds={f:('inline' if res.get(f) and not res[f][2][3] else 'outside' if res.get(f) else 'builtin') for f in info}
W=set(range(57,99))|set(range(119,143))
rows=[]
for f,v in info.items():
    if kinds[f]=='inline' and v['N'] in W:
        for l,fn in v['inits']:
            if fn: rows.append(('base',v['N'],f,fn,l,near(fn,1)))
for r,f,N in small:
    if N in W and f: rows.append(('small',N,None,f,r,near(f,1)))
print(len(rows),'candidate sites;', sum(1 for x in rows if x[5]),'within 1 call of an anchor')
for x in sorted(rows,key=lambda t:(not t[5],t[1])):
    if x[5]: print(x[0],x[1],hex(x[2]) if x[2] else '-',hex(x[3]),hex(x[4]),x[5])
pickle.dump(rows,open('/tmp/re/cands.pkl','wb'))
