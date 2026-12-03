exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import re,collections,pickle
from capstone import *
md=Cs(CS_ARCH_X86,CS_MODE_64)
n_,sva,vs,ra,rs=text; seg=d[ra:ra+rs]; T0=base+sva
def refs_to(s):
    t=va_of(d.find(s)); out=[]
    for m in re.finditer(rb'[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]',seg):
        p=m.start()
        if T0+p+7+struct.unpack_from('<i',seg,p+3)[0]==t: out.append(T0+p)
    return out
R=refs_to(b"SmallDynamicArray is out of elements %,u\0")
print(len(R))
rows=[]
for r in R:
    o=off(r); ins=list(md.disasm(d[o:o+0x30],r))
    N=None
    for i in ins[1:6]:
        m=re.match(r'(r8d|r8|edx|r9d), (0x[0-9a-f]+|\d+)$',i.op_str)
        if i.mnemonic=='mov' and m: N=int(m.group(2),0); break
        if i.mnemonic=='call': break
    # also look before the lea
    if N is None:
        ins2=list(md.disasm(d[o-0x20:o+8],r-0x20))
        for i in ins2:
            m=re.match(r'(r8d|r8), (0x[0-9a-f]+|\d+)$',i.op_str)
            if i.mnemonic=='mov' and m: N=int(m.group(2),0)
    rows.append((r,primary(r),N))
pickle.dump(rows,open('/tmp/re/small.pkl','wb'))
c=collections.Counter(x[2] for x in rows)
print(sorted(c.items(),key=lambda t:(t[0] is None, t[0] or 0)))
for r,f,N in rows[:3]:
    o=off(r)
    for i in md.disasm(d[o-0x10:o+0x20],r-0x10): print(hex(i.address),i.mnemonic,i.op_str)
    print()
