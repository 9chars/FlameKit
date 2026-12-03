exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import pickle,collections,re,sys
from capstone import *
md=Cs(CS_ARCH_X86,CS_MODE_64); md.detail=True
calls,jmps,leas=pickle.load(open('/tmp/re/xref.pkl','rb'))
info=pickle.load(open('/tmp/re/ginfo2.pkl','rb')); res=pickle.load(open('/tmp/re/emu_res2.pkl','rb'))
small=pickle.load(open('/tmp/re/small.pkl','rb'))
kind={f:('inline' if res.get(f) and not res[f][2][3] else 'outside' if res.get(f) else 'builtin') for f in info}
W2G={}
for g,v in info.items():
    W2G[g]=g
    for w in v['wrappers']: W2G[w]=g
SM=collections.defaultdict(list)
for r,f,N in small: SM[f].append((r,N))
chunks=collections.defaultdict(list)
for b,e,u in _pd:
    p=primary(base+b)
    if p: chunks[p].append((base+b,base+e))
def body(f):
    for b,e in sorted(chunks.get(f,[])):
        yield from md.disasm(d[off(b):off(b)+(e-b)],b)
def analyze(f):
    out={'lists':[],'small':SM.get(f,[]),'growcalls':[],'calls':collections.Counter()}
    for i in body(f):
        if i.mnemonic=='lea' and 'rip' in i.op_str:
            t=i.address+i.size+i.disp
            if t in W2G:
                g=W2G[t]; out['lists'].append((hex(i.address),hex(g),kind[g],info[g]['N']))
        if i.mnemonic=='call' and i.op_str.startswith('0x'):
            t=int(i.op_str,16)
            if t in info: out['growcalls'].append((hex(i.address),hex(t),kind[t],info[t]['N']))
            out['calls'][t]+=1
    return out
