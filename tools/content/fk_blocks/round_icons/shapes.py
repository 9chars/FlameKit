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
KINDS=['CurveQuarter','FlatQuarter','FlatHalf','RoundColumn','RoundFloor','QuarterSphere','RoundHalfArch','ConeRoof','BarrelVault','CurvedStair','CornerWall','RoomWalls','Tunnel','Frame','Rect4','Rect8','ThinColumn','RectThin']  # (22:05 tunnel, frame) (21:40 the diagonal wall and chimney taken out; 21:44 T wall, cross wall, room; 21:58 T and cross taken out)  # (20:26 the octagon taken out; 20:34 half arches; 20:45 cone roof, barrel vault; 20:48 curved stair; 21:08 the square half arch taken out) (18:54 the pillar taken out; 18:59 hollow spheres; 19:02 octagon; 19:18 sphere and half sphere taken out; 19:25 the half curved wall taken out, the octagon a quarter)
def shell(nx,ny,nz,c,r):
    # the cells the sphere surface (centre c, radius r, in cells) passes through: one cell thick, no holes
    out=set()
    for x in range(nx):
        for y in range(ny):
            for z in range(nz):
                lo=[max(a,min(p,a+1)) for a,p in zip((x,y,z),c)]
                mn=math.dist(lo,c)
                mx=math.dist([a if abs(a-p)>abs(a+1-p) else a+1 for a,p in zip((x,y,z),c)],c)
                if mn<=r<=mx: out.add((x,y,z))
    return out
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
    elif kind=='RoundFloor':
        sx,sy,sz=N,1,N
        for (x,z) in disc(N,N,N/2,N/2,N/2): out.add((x,0,z))
    elif kind=='QuarterSphere':
        sx,sy,sz=N,N//2,N//2; out=shell(N,N//2,N//2,(N/2,0,0),N/2-0.5)
    elif kind=='RoundHalfArch':
        # the same, its outside round too: a quarter circle band N/4 wide
        sx,sy,sz=N,N,1; r=N-N//4
        for x in range(N):
            for y in range(N):
                if r<math.hypot(x+0.5,y+0.5)<=N: out.add((x,y,0))
    elif kind=='ConeRoof':
        # a quarter of a cone roof, a shell one cell thick: its point above the corner (0,0) N up, its edge N from it
        sx,sy,sz=N,N,N
        for x in range(N):
            for z in range(N):
                dmin=math.hypot(x,z); dmax=math.hypot(x+1,z+1)
                if dmin>=N: continue
                lo=N*(1-min(dmax,N)/N); hi=N*(1-dmin/N)
                for y in range(int(math.floor(lo)),int(math.ceil(hi))):
                    if 0<=y<N: out.add((x,y,z))
    elif kind=='BarrelVault':
        # a quarter of a tunnel's ceiling: the quarter curved wall's arc standing up (x, y), N long
        sx,sy,sz=N,N,N
        for (x,y) in ring(N,N,0,0,N):
            for z in range(N): out.add((x,y,z))
    elif kind=='CurvedStair':
        # a quarter turn of stairs around the corner (0,0), from N/2 to N out: N steps of one cell, each on a slab two
        # cells thick; the first step at the x axis, the last at the z axis
        sx,sy,sz=N,N,N
        for x in range(N):
            for z in range(N):
                d=math.hypot(x+0.5,z+0.5)
                if not (N/2<=d<N): continue
                h=min(N,int(math.atan2(z+0.5,x+0.5)/(math.pi/2)*N)+1)
                for y in range(max(0,h-2),h): out.add((x,y,z))
    elif kind=='CornerWall':
        # two walls in an L, N long and N high
        sx,sy,sz=N,N,N
        out={(x,y,z) for x in range(N) for z in range(N) for y in range(N) if x==0 or z==0}
    elif kind in ('TWall','CrossWall','RoomWalls'):
        # T: a wall along one side and one from its middle across; cross: two walls crossing in the middle; room: all
        # four sides (N long, N high, one cell thick)
        sx,sy,sz=N,N,N; m=N//2
        on={'TWall':lambda x,z: z==0 or x==m,'CrossWall':lambda x,z: x==m or z==m,
            'RoomWalls':None}[kind]
        if kind=='RoomWalls':   # (22:07) a hollow cube: all six sides
            out={(x,y,z) for x in range(N) for z in range(N) for y in range(N) if 0 in (x,y,z) or N-1 in (x,y,z)}
        else:
            out={(x,y,z) for x in range(N) for z in range(N) for y in range(N) if on(x,z)}
    elif kind=='Tunnel':
        # a square tube along x: floor, ceiling and two walls, open at both ends (N long, wide and high)
        sx,sy,sz=N,N,N
        out={(x,y,z) for x in range(N) for y in range(N) for z in range(N) if y in (0,N-1) or z in (0,N-1)}
    elif kind=='Frame':
        # the cube's twelve edges as beams one cell thick
        sx,sy,sz=N,N,N
        e=lambda v: v in (0,N-1)
        out={(x,y,z) for x in range(N) for y in range(N) for z in range(N) if e(x)+e(y)+e(z)>=2}
    elif kind in ('Rect4','Rect8'):
        # (2026-11-30 08:49) the terrain Cube 1m (2 x 2 x 2) made 4 or 8 m long: drawn at its own length (8 or 16 cells)
        L=8 if kind=='Rect4' else 16
        sx,sy,sz=L,2,2
        out={(x,y,z) for x in range(L) for y in range(2) for z in range(2)}
    elif kind=='ThinColumn':
        # (09:39) the 2m Column (1 x 4 x 1) 8 cells high
        sx,sy,sz=1,8,1
        out={(0,y,0) for y in range(8)}
    elif kind=='RectThin':
        # (09:59) a ground block 0.5 m thick, 4 m long (8 cells)
        sx,sy,sz=8,1,1
        out={(x,0,0) for x in range(8)}
    return sx,sy,sz,out
if __name__=='__main__':
    for k in KINDS:
        for N in (4,8):
            sx,sy,sz,c=cells(k,N); print(k,N,(sx,sy,sz),len(c))
