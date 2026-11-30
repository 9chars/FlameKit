# FlameKit round shape icons (owner 2026-11-29 13:25 / 18:42): each kind drawn from its own cells (shapes.py, the same
# rules as custom_blocks.cpp round_cells) in the game's icon colours, then the FlameKit mark (as ../shape_icons/compose.py).
import math, numpy as np
from PIL import Image, ImageDraw, ImageFilter
from shapes import cells, KINDS
TOP=(255,200,68); FRONT=(247,131,29); RIGHT=(176,90,26); LEFT=(214,112,27); BACK=(150,76,24); BOTTOM=(120,60,20)
def faces(c):
    out=[]
    for (x,y,z) in c:
        for n,quad,col in (((0,1,0),[(x,y+1,z),(x+1,y+1,z),(x+1,y+1,z+1),(x,y+1,z+1)],TOP),
                           ((0,-1,0),[(x,y,z),(x+1,y,z),(x+1,y,z+1),(x,y,z+1)],BOTTOM),
                           ((0,0,-1),[(x,y,z),(x+1,y,z),(x+1,y+1,z),(x,y+1,z)],FRONT),
                           ((0,0,1),[(x,y,z+1),(x+1,y,z+1),(x+1,y+1,z+1),(x,y+1,z+1)],BACK),
                           ((1,0,0),[(x+1,y,z),(x+1,y,z+1),(x+1,y+1,z+1),(x+1,y+1,z)],RIGHT),
                           ((-1,0,0),[(x,y,z),(x,y,z+1),(x,y+1,z+1),(x,y+1,z)],LEFT)):
            if (x+n[0],y+n[1],z+n[2]) in c: continue
            out.append((n,quad,col))
    return out
def render(c, yaw=-30, pitch=-24, size=256, ss=4, margin=18):
    cy,sy=math.cos(math.radians(yaw)),math.sin(math.radians(yaw)); cp,sp=math.cos(math.radians(pitch)),math.sin(math.radians(pitch))
    def tf(p):
        x,y,z=p; x2=x*cy-z*sy; z2=x*sy+z*cy   # yaw around y
        y3=y*cp-z2*sp; z3=y*sp+z2*cp           # pitch
        return x2,y3,z3
    view=np.array([0,0,1.0])
    polys=[]
    for n,quad,col in faces(c):
        tn=np.array(tf(n)); 
        if tn[2]>=-1e-6: continue   # facing away (camera looks +z)
        pts=[tf(p) for p in quad]; depth=sum(p[2] for p in pts)/4
        polys.append((depth,[(p[0],-p[1]) for p in pts],col))
    xs=[p[0] for _,q,_ in polys for p in q]; ys=[p[1] for _,q,_ in polys for p in q]
    w=max(xs)-min(xs); h=max(ys)-min(ys); sc=(size-2*margin)/max(w,h)
    ox=(size-w*sc)/2-min(xs)*sc; oy=(size-h*sc)/2-min(ys)*sc
    img=Image.new('RGBA',(size*ss,size*ss),(0,0,0,0)); d=ImageDraw.Draw(img)
    for depth,q,col in sorted(polys,key=lambda t:-t[0]):
        d.polygon([((px*sc+ox)*ss,(py*sc+oy)*ss) for px,py in q],fill=col+(255,))
    return img.resize((size,size),Image.LANCZOS)
em=Image.open('../shape_icons/emblem_solid.png')
bw=96; bh=round(em.size[1]*bw/em.size[0]); badge=em.resize((bw,bh),Image.LANCZOS)
sh=Image.new('RGBA',(bw+16,bh+16),(0,0,0,0)); sh.paste((0,0,0,150),(8,10),badge.split()[3]); sh=sh.filter(ImageFilter.GaussianBlur(3))
bg=(22,38,58,255)
P=Image.new('RGBA',(len(KINDS)*264+8,264+8+96),bg)
for i,k in enumerate(KINDS):
    sx,sy,sz,c=cells(k,16)
    view={'CurveQuarter':(20,-55),'CurveHalf':(200,-42),'RoundFloor':(-30,-30),'Sphere':(-30,-25),'HalfSphere':(-30,-25),'QuarterSphere':(200,-25),'HalfArch':(-25,-18),'RoundHalfArch':(-25,-18),'ConeRoof':(-160,-30),'BarrelVault':(60,-25),'CurvedStair':(-30,-35),'DiagonalWall':(-30,-25),'CornerWall':(200,-25),'TWall':(200,-25),'CrossWall':(-30,-30),'RoomWalls':(-30,-35),'Tunnel':(-30,-25),'Frame':(-30,-30),'Chimney':(-30,-30),'Rect4':(-25,-22),'Rect8':(-25,-22),'ThinColumn':(-35,-20),'RectThin':(-25,-22)}.get(k,(-30,-24))
    im=render(c,yaw=view[0],pitch=view[1])
    im.save('src_%d.png'%i)
    x=256-bw-4; y=256-bh-4
    out=Image.new('RGBA',(256,256),(0,0,0,0)); out.alpha_composite(im); out.alpha_composite(sh,(x-8,y-8)); out.alpha_composite(badge,(x,y))
    out.save('round_%d.png'%i)
    P.alpha_composite(out,(8+i*264,8)); P.alpha_composite(out.resize((70,70),Image.LANCZOS),(8+i*264,272))
P.save('preview.png')
