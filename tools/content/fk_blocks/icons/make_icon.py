# Red Luminescent Block icon: the red cube + a flat pattern like the block's own texture (owner's close-up 12:01):
# crisp dark diamond lines (each diamond with an inner diamond), lighter red between, darker purple cloudy patches,
# then the soft fire glows the owner picked (11:49).
from PIL import Image, ImageDraw, ImageFilter
import numpy as np, numpy.linalg as la, sys
S=512; rng=np.random.default_rng(11)
LINE=float(sys.argv[1]) if len(sys.argv)>1 else 0.55   # how dark the lines get (0 = none)
CLOUD=float(sys.argv[2]) if len(sys.argv)>2 else 0.35  # how dark the cloudy patches get
# 1. the pattern in face space: diamonds on a 45-degree lattice, each with an inset diamond; slightly uneven
lines=Image.new('L',(S,S),0); fill=Image.new('L',(S,S),0); d=ImageDraw.Draw(lines); f=ImageDraw.Draw(fill)
c=int(sys.argv[4]) if len(sys.argv)>4 else 80
for i in range(-2,S//c+3):
    for j in range(-2,2*S//c+3):
        cx=i*c+(c/2 if j%2 else 0)+rng.uniform(-2,2); cy=j*c/2+rng.uniform(-2,2)
        r=c/2-1
        outer=[(cx,cy-r),(cx+r,cy),(cx,cy+r),(cx-r,cy)]
        f.polygon(outer,fill=int(rng.uniform(120,255)))
        d.polygon(outer,outline=255,width=4)
        if rng.random()<0.8:
            k=rng.uniform(0.45,0.62); inner=[(cx,cy-r*k),(cx+r*k,cy),(cx,cy+r*k),(cx-r*k,cy)]
            d.polygon(inner,outline=255,width=3)
lines=np.asarray(lines.filter(ImageFilter.GaussianBlur(0.6))).astype(float)/255
fill=np.asarray(fill).astype(float)/255
def noise(scale,seed):
    g=np.random.default_rng(seed).random((S//scale+2,S//scale+2))
    return np.asarray(Image.fromarray((g*255).astype('uint8')).resize((S,S),Image.BICUBIC).filter(ImageFilter.GaussianBlur(scale/3))).astype(float)/255
show=np.clip((noise(64,3)*0.7+noise(24,4)*0.3-0.2)*2.5,0,1)          # where the diamonds show strongly
cloud=np.clip((noise(48,5)*0.6+noise(16,6)*0.4-0.5)*2.5,0,1)           # darker patches
# 2. onto the three visible faces of the cube (perspective fit of the square onto each face)
def coeffs(quad):
    A=[];B=[]
    for (x,y),(u,v) in zip(quad,[(0,0),(S,0),(S,S),(0,S)]):
        A+= [[x,y,1,0,0,0,-u*x,-u*y],[0,0,0,x,y,1,-v*x,-v*y]]; B+=[u,v]
    return tuple(la.solve(np.array(A,float),np.array(B,float)))
def warp(arr,quad):
    im=Image.fromarray((arr*255).clip(0,255).astype('uint8'))
    return np.asarray(im.transform((S,S),Image.PERSPECTIVE,coeffs(quad),Image.BILINEAR)).astype(float)/255
faces={'top':[(215,35),(482,72),(352,112),(38,88)],'left':[(38,88),(352,112),(340,475),(60,385)],
       'right':[(352,112),(482,72),(462,340),(340,475)]}
L=np.zeros((S,S)); F=np.zeros((S,S)); C=np.zeros((S,S))
for name,q in faces.items():
    m=Image.new('L',(S,S),0); ImageDraw.Draw(m).polygon(q,fill=255); m=np.asarray(m.filter(ImageFilter.GaussianBlur(2))).astype(float)/255
    k=0.7 if name=='top' else 1.0
    L+=warp(lines*show,q)*m*k; F+=warp(fill*show,q)*m*k; C+=warp(cloud,q)*m*k
base=np.asarray(Image.open('/tmp/red_hue.png').convert('RGBA')).astype(float)
rgb=base[...,:3].copy(); a=base[...,3]
purple=np.array([70,15,45],float)
rgb=rgb*(1-C[...,None]*CLOUD)+purple*C[...,None]*CLOUD                   # cloudy darker areas
rgb=rgb*(1+F[...,None]*0.10*np.array([1,0.6,0.6]))                        # the diamonds' faces a little lighter
rgb=rgb*(1-L[...,None]*LINE)+purple*L[...,None]*LINE*0.6                  # crisp dark lines
# 3. the soft fire glows (the 11:49 pick)
rng=np.random.default_rng(7)
m=np.asarray(Image.fromarray((a>250).astype('uint8')*255).filter(ImageFilter.MinFilter(15)))>0
pts=np.argwhere(m); sel=pts[rng.choice(len(pts),150,replace=False)]
glow=np.zeros((S,S,3)); yy,xx=np.mgrid[0:S,0:S]
for (y,x) in sel:
    r=rng.uniform(2.5,5.0); s=rng.uniform(0.25,0.5); col=np.array([255,rng.uniform(140,215),rng.uniform(30,80)])*s
    R=int(r*7); y0,y1=max(0,y-R),min(S,y+R+1); x0,x1=max(0,x-R),min(S,x+R+1)
    d2=(yy[y0:y1,x0:x1]-y)**2+(xx[y0:y1,x0:x1]-x)**2
    glow[y0:y1,x0:x1]+=(np.exp(-d2/(2*r*r))+0.45*np.exp(-d2/(2*(r*2.2)**2)))[...,None]*col
rgb=np.clip(rgb+glow*(a[...,None]/255),0,255)
out=np.dstack([rgb,a]).astype('uint8')
Image.fromarray(out,'RGBA').save(sys.argv[3] if len(sys.argv)>3 else '/tmp/emb/red_v2.png')
