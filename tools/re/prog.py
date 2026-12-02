from pe import *
import re
def strat(p):
    r=p-base
    if 0<=r<len(img):
        e=img.find(b'\x00',r); s=img[r:e]
        if 2<len(s)<80 and all(32<=c<127 for c in s): return s.decode()
    return None
def programs():
    # descriptors: {char* name; u64 len; fn update; ...}; name is a string in .rdata with len matching
    out={}
    rd=[s for s in pe.sections if s.Name.startswith(b'.rdata')][0]
    lo=rd.VirtualAddress; hi=lo+rd.Misc_VirtualSize
    for d in range(lo, hi-0x18, 8):
        p,n,f=struct.unpack_from('<QQQ',img,d)
        if not (0<n<80) or not (base<=f<base+len(img)) or not (base<=p<base+len(img)): continue
        s=strat(p)
        if s and len(s)==n and '_' in s and s.islower():
            tx=[x for x in pe.sections if x.Name.startswith(b'.text')][0]
            if tx.VirtualAddress<=f-base<tx.VirtualAddress+tx.Misc_VirtualSize:
                out[f]=(s,base+d)
    return out
def func_start(addr):
    r=addr-base
    p=r
    while p>r-0x8000:
        if img[p-1]==0xCC and img[p]!=0xCC: return base+p
        p-=1
    return None
def callers_chain(addr, P, depth=4):
    res=[]
    frontier=[(func_start(addr),[])]
    seen=set()
    for _ in range(depth):
        nxt=[]
        for f,path in frontier:
            if f is None or f in seen: continue
            seen.add(f)
            if f in P: res.append((P[f][0],path+[hex(f)])); continue
            for c in calls_to(f):
                nxt.append((func_start(c),path+[hex(f)]))
        frontier=nxt
    return res
