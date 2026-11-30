# (2026-11-30 16:47) The 8 sample textures shown to the owner (he picked 5, Amethyst Geode: amethyst.py makes it at 1024 px).
# Original seamless (tileable) block textures, generated from noise: each is periodic in x and y.
import numpy as np
from PIL import Image
N=512; rng=np.random.default_rng(7)
def fnoise(beta=2.0, seed=0, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return (z-z.min())/(z.max()-z.min())
def voronoi(k, seed, n=N, jitter=1.0):
    r=np.random.default_rng(seed); pts=r.random((k,2))*n
    y,x=np.mgrid[0:n,0:n].astype(float)
    d1=np.full((n,n),1e9); d2=np.full((n,n),1e9); idx=np.zeros((n,n),int)
    for i,(px,py) in enumerate(pts):
        dx=np.abs(x-px); dx=np.minimum(dx,n-dx); dy=np.abs(y-py); dy=np.minimum(dy,n-dy); d=np.hypot(dx,dy)
        m=d<d1; d2=np.where(m,d1,np.minimum(d2,d)); idx=np.where(m,i,idx); d1=np.where(m,d,d1)
    return d1,d2,idx
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(h): h=h.lstrip('#'); return np.array([int(h[i:i+2],16) for i in (0,2,4)],float)
def save(a,name): Image.fromarray(np.clip(a,0,255).astype(np.uint8)).save(name+'.png')
out={}
# 1 Ember Obsidian: black glass with glowing cracks
d1,d2,_=voronoi(38,1); edge=d2-d1; n1=fnoise(2.2,2); n2=fnoise(1.6,3)
crack=np.exp(-(edge+ (n1-0.5)*10)**2/6); glow=crack*(0.5+0.8*n2)
base=lerp(col('0d0b10'),col('2a2433'),n1**1.5)
a=lerp(base,col('ff6a1a'),glow*1.1); a=lerp(a,col('ffd27a'),np.clip(glow-0.6,0,1)*2)
out['ember_obsidian']=a
# 2 Runic Slate: dark slabs, carved faint cyan runes
n1=fnoise(2.0,4); n2=fnoise(2.6,5)
y,x=np.mgrid[0:N,0:N]; tile=128
gx=np.minimum(x%tile,tile-x%tile); gy=np.minimum(y%tile,tile-y%tile); grout=np.exp(-np.minimum(gx,gy)**2/8)
cell=((x//tile)*7+(y//tile)*13)%5
base=lerp(col('2c3138'),col('46505a'),n1)*(0.88+0.12*n2[...,None]); base*= (1-0.07*cell[...,None]/4)
runes=np.zeros((N,N)); r=np.random.default_rng(9)
for cx in range(4):
    for cy in range(4):
        if r.random()<0.55:
            ox,oy=cx*tile+64,cy*tile+64
            for _ in range(4):
                ang=r.random()*np.pi; L=r.integers(18,34); t=np.linspace(-1,1,80)
                px=(ox+np.cos(ang)*L*t+r.integers(-12,12)).astype(int)%N; py=(oy+np.sin(ang)*L*t+r.integers(-12,12)).astype(int)%N
                runes[py,px]=1
from PIL import ImageFilter
rimg=Image.fromarray((runes*255).astype(np.uint8)).filter(ImageFilter.MaxFilter(3)).filter(ImageFilter.GaussianBlur(1.6))
ru=np.asarray(rimg).astype(float)/255
a=lerp(base,col('121519'),grout*0.9); a=lerp(a,col('5ff2ff'),ru*0.85)
out['runic_slate']=a
# 3 Mossy Cobblestone
d1,d2,idx=voronoi(55,11); edge=d2-d1; n1=fnoise(2.4,12); n2=fnoise(1.8,13)
shade=np.random.default_rng(3).random(55)[idx]
bevel=np.clip(edge/16,0,1)**0.6
stone=lerp(col('5f5c55'),col('a29d91'),0.45*shade+0.55*n1)*(0.7+0.38*bevel)[...,None]
gap=np.clip(1.6-edge/2.2,0,1)
moss=np.clip(gap*(n2*2.2-0.5),0,1)+np.clip((n2-0.72)*4,0,1)*np.clip(1-edge/10,0,1)
a=lerp(stone,col('25231f'),gap*0.9); a=lerp(a,lerp(col('3d5622'),col('7a9a35'),n1),np.clip(moss,0,1))
out['mossy_cobble']=a
# 4 Verdigris Plates: copper panels with patina and rivets
n1=fnoise(2.2,21); n2=fnoise(1.4,22); n3=fnoise(2.8,23)
P=256; px=x%P; py=y%P; seam=np.exp(-np.minimum(np.minimum(px,P-px),np.minimum(py,P-py))**2/6)
riv=np.zeros((N,N))
for cx in (16,P-16):
    for cy in range(16,P,56):
        for X,Y in ((cx,cy),(cy,cx)):
            dd=np.hypot(((px-X+P/2)%P)-P/2,((py-Y+P/2)%P)-P/2); riv=np.maximum(riv,np.clip(1-dd/6,0,1))
copper=lerp(col('7a4a2a'),col('b8763f'),n3)
pat=np.clip((n1*1.4+n2*0.6-0.95)*2.2,0,1)
a=lerp(copper,lerp(col('3f8f7c'),col('7fc4b0'),n3),pat); a=lerp(a,col('2b1a10'),seam*0.8)
a=lerp(a,col('d9a46a'),riv**0.6*0.9)
out['verdigris_plates']=a
# 5 Amethyst Geode: faceted purple crystal
d1,d2,idx=voronoi(70,31); edge=d2-d1; r=np.random.default_rng(5); fac=r.random(70)[idx]; n1=fnoise(2.0,32)
a=lerp(col('2e1648'),col('9b6ad6'),0.55*fac+0.45*n1)
a=lerp(a,col('e8d6ff'),np.exp(-edge**2/3)*0.8); a=lerp(a,col('180a26'),np.clip(1-d1/40,0,1)**3*0.3)
out['amethyst_geode']=a
# 6 Herringbone Oak
n1=fnoise(2.6,41); bw=32; L=128
u=(x+y)%N; v=(x-y)%N
blk=((u//L)+(v//L))%2
along=np.where(blk==0,u,v); across=np.where(blk==0,v,u)
plank=across//bw; r=np.random.default_rng(4); tint=r.random(64)[(plank+ (along//L)*7)%64]
grain=0.5+0.5*np.sin(across*0.9+ fnoise(1.8,42)*18+tint*30)
a=lerp(col('6b4325'),col('b07a45'),0.5*tint+0.3*grain+0.2*n1)
edges=np.exp(-np.minimum(across%bw,bw-across%bw)**2/2)+np.exp(-np.minimum(along%L,L-along%L)**2/2)
a=lerp(a,col('2e1b0e'),np.clip(edges,0,1)*0.8)
out['herringbone_oak']=a
# 7 Jade Marble: green stone with pale veins (turbulent bands, periodic)
n1=fnoise(4.2,51); n2=fnoise(2.2,52); n3=fnoise(4.0,53)
ph=2*np.pi*(x/N*2+y/N*1)+n1*10
vein=np.clip(((1-np.abs(np.sin(ph)))-0.55)*2.6,0,1)**1.5
ph2=2*np.pi*(x/N*1-y/N*2)+n3*12
vein2=np.clip(((1-np.abs(np.sin(ph2)))-0.8)*4,0,1)*0.6
a=lerp(col('174a36'),col('4f9c77'),n2*0.75+n3*0.25); a=lerp(a,col('0e2e22'),np.clip(n1-0.6,0,1)*1.2)
a=lerp(a,col('dff0d8'),np.clip(vein+vein2,0,1)*0.85)
out['jade_marble']=a
# 8 Sunstone Brick: carved warm sandstone bricks
n1=fnoise(2.3,61); n2=fnoise(1.7,62)
bh,bwd=64,128; row=y//bh; xx=(x+(row%2)*bwd//2)%N
mort=np.exp(-np.minimum(np.minimum(y%bh,bh-y%bh),np.minimum(xx%bwd,bwd-xx%bwd))**2/5)
r=np.random.default_rng(8); bt=r.random(200)[(row*9+xx//bwd)%200]
a=lerp(col('a8683a'),col('e2b06e'),0.45*bt+0.55*n1)*(0.9+0.15*n2[...,None]); a=lerp(a,col('5a3a22'),mort*0.85)
out['sunstone_brick']=a
for k,v in out.items(): save(v,k)
print(list(out))
