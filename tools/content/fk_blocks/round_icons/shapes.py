import math
def fix4(s,center):
    s=set(s); changed=True
    while changed:
        changed=False
        for (x,z) in sorted(s):
            for dx,dz in ((1,1),(1,-1),(-1,1),(-1,-1)):
                if (x+dx,z+dz) in s and (x+dx,z) not in s and (x,z+dz) not in s:
                    a,b=(x+dx,z),(x,z+dz)
                    da=math.hypot(a[0]+0.5-center[0],a[1]+0.5-center[1]); db=math.hypot(b[0]+0.5-center[0],b[1]+0.5-center[1])
                    s.add(a if da>=db else b); changed=True
    return s
def ring(nx,nz,cx,cz,r):
    s=set()
    for x in range(nx):
        for z in range(nz):
            d=math.hypot(x+0.5-cx,z+0.5-cz)
            if r-1<=d<r: s.add((x,z))
    return fix4(s,(cx,cz))
def disc(nx,nz,cx,cz,r):
    return {(x,z) for x in range(nx) for z in range(nz) if math.hypot(x+0.5-cx,z+0.5-cz)<=r}
KINDS=['CurveQuarter','CurveHalf','FlatQuarter','FlatHalf','RoundColumn','Pillar','RoundFloor']
def cells(kind,N):
    """-> (sx,sy,sz, set of (x,y,z)); y up, walls 1 cell thick"""
    out=set()
    if kind=='CurveQuarter':
        sx,sy,sz=N,N,N
        for (x,z) in ring(N,N,0,0,N):
            for y in range(N): out.add((x,y,z))
    elif kind=='CurveHalf':
        sx,sy,sz=N,N,N//2
        for (x,z) in ring(N,N//2,N/2,0,N/2):
            for y in range(N): out.add((x,y,z))
    elif kind=='FlatQuarter':
        sx,sy,sz=N,N,1
        for (x,y) in disc(N,N,0,0,N): out.add((x,y,0))
    elif kind=='FlatHalf':
        sx,sy,sz=N,N//2,1
        for (x,y) in disc(N,N//2,N/2,0,N/2): out.add((x,y,0))
    elif kind=='RoundColumn':
        d=max(4,N//2); sx,sy,sz=d,N,d
        for (x,z) in disc(d,d,d/2,d/2,d/2):
            for y in range(N): out.add((x,y,z))
    elif kind=='Pillar':
        s=max(2,N//4); b=s+2; h=max(1,N//8); sx,sy,sz=b,N,b
        for y in range(N):
            w=b if (y<h or y>=N-h) else s; o=(b-w)//2
            for x in range(o,o+w):
                for z in range(o,o+w): out.add((x,y,z))
    elif kind=='RoundFloor':
        sx,sy,sz=N,1,N
        for (x,z) in disc(N,N,N/2,N/2,N/2): out.add((x,0,z))
    return sx,sy,sz,out
if __name__=='__main__':
    for k in KINDS:
        for N in (4,8):
            sx,sy,sz,c=cells(k,N); print(k,N,(sx,sy,sz),len(c))
