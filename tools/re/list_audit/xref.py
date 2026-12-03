exec(open('/tmp/re/pe_load.py').read()); exec(open('/tmp/re/pdata.py').read())
import re, pickle, collections
n_,sva,vs,ra,rs=text; seg=d[ra:ra+rs]; T0=base+sva
calls=collections.defaultdict(list); jmps=collections.defaultdict(list); leas=collections.defaultdict(list)
for m in re.finditer(rb'[\xe8\xe9]',seg):
    p=m.start()
    if p+5>len(seg): continue
    t=T0+p+5+struct.unpack_from('<i',seg,p+1)[0]
    if T0<=t<T0+rs:
        (calls if seg[p]==0xe8 else jmps)[t].append(T0+p)
for m in re.finditer(rb'[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]',seg):
    p=m.start(); t=T0+p+7+struct.unpack_from('<i',seg,p+3)[0]
    if T0<=t<T0+rs: leas[t].append(T0+p)
pickle.dump((dict(calls),dict(jmps),dict(leas)),open('/tmp/re/xref.pkl','wb'))
print(len(calls),len(jmps),len(leas))
