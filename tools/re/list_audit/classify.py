exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import re, pickle, collections
from capstone import *
md=Cs(CS_ARCH_X86,CS_MODE_64)
s=b"No allocator set in BaseDynamicArray"; sva_=va_of(d.find(s))
n_,sva,vs,ra,rs=text; seg=d[ra:ra+rs]
refs=[]
for m in re.finditer(rb'[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]',seg):
    p=m.start(); disp=struct.unpack_from('<i',seg,p+3)[0]
    if base+sva+p+7+disp==sva_: refs.append(base+sva+p)
G=collections.defaultdict(list)
for r in refs: G[primary(r)].append(r)
def dis(f,end):
    o=off(f)
    return list(md.disasm(d[o:o+(end-f)],f))
info={}
for f,rr in G.items():
    ins=dis(f,max(rr)) if max(rr)-f<0x3000 else []
    cmps=collections.Counter(); movs=set(); ao=set(); leas=set(); es=None
    for k,i in enumerate(ins):
        op=i.op_str; mn=i.mnemonic
        m=re.match(r'(\w+), (0x[0-9a-f]+|\d+)$',op)
        if mn=='cmp' and m: cmps[int(m.group(2),0)]+=1
        if mn=='mov' and m and m.group(1) in ('edx','r8d','eax','ecx','r9d','rdx','r8'): movs.add(int(m.group(2),0))
        m=re.match(r'byte ptr \[\w+ \+ (0x[0-9a-f]+)\], 1$',op)
        if mn=='test' and m: ao.add(int(m.group(1),16))
        m=re.match(r'(\w+), \[(rcx|rdi|rbx|rsi|rbp|r1[2-5]) \+ (0x[0-9a-f]+)\]$',op)
        if mn=='lea' and m: leas.add(int(m.group(3),16))
    cand=[c for c in cmps if c in movs and 1<=c<10**7]
    kind='inline' if any(x in leas for x in [a+8 for a in ao]) else ('external' if ao else '?')
    N=max(cand) if cand else None
    info[f]=dict(kind=kind,refs=rr,N=N,cand=sorted(cand),ao=sorted(ao),leas=sorted(leas),size=max(rr)-f)
pickle.dump(info,open('/tmp/re/ginfo.pkl','wb'))
c=collections.Counter(v['N'] for v in info.values())
print(collections.Counter(v['kind'] for v in info.values()))
print('inline N unknown',sum(1 for v in info.values() if v['kind']=='inline' and v['N'] is None))
print(len(info),'functions;', 'N unknown:',c[None])
print(sorted(((k,v) for k,v in c.items() if k), key=lambda t:t[0])[:60])
