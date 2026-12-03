# function bounds from .pdata (RUNTIME_FUNCTION), following chained unwind info to the primary function
import bisect
_pd=[]
_dirs=struct.unpack_from('<IIIIII',d,opt+112+3*8)  # exception dir = index 3
pd_rva,pd_sz=_dirs[0],_dirs[1]
for i in range(pd_sz//12):
    b,e,u=struct.unpack_from('<III',d,off(base+pd_rva)+12*i); _pd.append((b,e,u))
_pd.sort()
_starts=[x[0] for x in _pd]
def rf_of(va):
    rva=va-base; i=bisect.bisect_right(_starts,rva)-1
    if i<0: return None
    b,e,u=_pd[i]
    return (b,e,u) if b<=rva<e else None
def primary(va):
    r=rf_of(va)
    while r:
        b,e,u=r
        uo=off(base+(u&~1)) if not (u&1) else None
        if uo is None: return base+b
        ver_flags,prolog,cnt,frame=d[uo],d[uo+1],d[uo+2],d[uo+3]
        flags=ver_flags>>3
        if flags & 4:  # UNW_FLAG_CHAININFO
            n=(cnt+1)&~1
            cb,ce,cu=struct.unpack_from('<III',d,uo+4+2*n)
            r=(cb,ce,cu); continue
        return base+b
def bounds(va):
    r=rf_of(va); return (base+r[0],base+r[1]) if r else None
