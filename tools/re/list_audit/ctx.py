exec(open('/tmp/re/fa.py').read())
import sys
def strs(f,depth=1,seen=None):
    seen=seen if seen is not None else set(); out=[]
    if f in seen or f is None: return out
    seen.add(f)
    for i in body(f):
        if i.mnemonic=='lea' and 'rip' in i.op_str:
            t=i.address+i.size+i.disp; o=off(t)
            if o:
                s=d[o:o+80].split(b'\0')[0]
                if len(s)>=5 and all(32<=c<127 for c in s) and b'%' not in s[:1]: out.append(s.decode())
    if depth>0:
        a=analyze(f)
        for c in list(a['calls'])[:40]:
            if primary(c)==c: out+=strs(c,depth-1,seen)
    return out
def callers(f): return sorted(set(primary(c) for c in calls.get(f,[]) if primary(c)))
for a in sys.argv[1:]:
    f=primary(int(a,16)) or int(a,16)
    s=[x for x in strs(f,1) if not x.startswith(('Invalid','SmallDynamic','No allocator','Out of memory','Cannot increase'))]
    cs=callers(f)
    cstr=[]
    for c in cs[:4]: cstr+= [x for x in strs(c,0) if not x.startswith(('Invalid','SmallDynamic','No allocator','Out of memory','Cannot increase'))][:3]
    print(hex(f),'|',s[:8],'| callers',[hex(c) for c in cs[:5]],cstr[:6])
