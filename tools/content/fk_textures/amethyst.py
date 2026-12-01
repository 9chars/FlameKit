# (2026-11-30, owner 16:51 "lets try the Amethyst Geode one") The Amethyst Block's textures, made by FlameKit (not game
# art): seamless (tileable) 2048 px. Writes amethyst_{albedo,normal,roughness,height,ao}.png.
# History: 19:49 more cracks / contrast; 19:57 a geode of crystal points like the owner's photo (git 4cb6809).
# 20:10 owner: "that looks good, but can you make it look like a flat cut stone?": a polished slab of the same amethyst.
# The crystals are cut through: angular grains (the crystals' cross-sections, where they overlap the higher one shows,
# as before), each with growth bands following its hexagonal outline, deep violet to lavender, thin pale quartz lines
# between grains, some milky quartz, depth (a blurred copy of the colour under the sharp one, like looking into
# polished stone), fine polish scratches. Flat: the normal map only has the faint grain lines and scratches; glossy.
import numpy as np
from PIL import Image
N=2048
def fnoise(beta, seed, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return ((z-z.min())/(z.max()-z.min())).astype(np.float32)
def blur(a, s):   # periodic gaussian blur (tiles)
    f=np.fft.fftfreq(N)[:,None]**2+np.fft.fftfreq(N)[None,:]**2
    if a.ndim==3: return np.dstack([blur(a[...,i],s) for i in range(a.shape[2])])
    return np.fft.ifft2(np.fft.fft2(a)*np.exp(-2*np.pi**2*s*s*f)).real.astype(np.float32)
# crystal cross-sections: hexagons (stretched, leaning), many sizes; the higher one owns the pixel
rng=np.random.default_rng(21)
H=np.full((N,N),-1,np.float32); cid=np.zeros((N,N),np.int32); band=np.zeros((N,N),np.float32)
tip_=np.zeros((N,N),np.float32)
ang6=np.arange(6)*np.pi/3
K=9000
tone=rng.random(K).astype(np.float32); bandw=(10+16*rng.random(K)).astype(np.float32)
for k in range(K):
    R=float(np.clip(8+rng.pareto(1.8)*14,8,90))
    cx,cy=rng.random(2)*N; th=rng.random()*np.pi/3
    lean=rng.normal(size=2)*0.25*R; Ht=R*(0.9+0.5*rng.random())
    r=int(R*1.6+abs(lean).max())+2
    ix=(np.arange(int(cx)-r,int(cx)+r+1))%N; iy=(np.arange(int(cy)-r,int(cy)+r+1))%N
    px=np.arange(int(cx)-r,int(cx)+r+1,dtype=np.float32)[None,:]-cx-lean[0]
    py=np.arange(int(cy)-r,int(cy)+r+1,dtype=np.float32)[:,None]-cy-lean[1]
    st=1+0.6*rng.random(); ax=rng.random()*np.pi; ca,sa=np.cos(ax),np.sin(ax)
    u=px*ca+py*sa; v=-px*sa+py*ca; u=u/st; px2=u*ca-v*sa; py2=u*sa+v*ca
    hexd=np.max([px2*np.cos(t+th)+py2*np.sin(t+th) for t in ang6],axis=0)
    tip=1-hexd/R; h=np.where(tip>0,Ht*tip,-1).astype(np.float32)
    sub=np.ix_(iy,ix); old=H[sub]; m=h>old
    if not m.any(): continue
    H[sub]=np.where(m,h,old); cid[sub]=np.where(m,k,cid[sub])
    band[sub]=np.where(m,hexd,band[sub]); tip_[sub]=np.where(m,np.clip(tip,0,1),tip_[sub])
# grain boundaries: where the owner changes
edge=((cid!=np.roll(cid,1,0))|(cid!=np.roll(cid,1,1))).astype(np.float32)
edge=np.clip(blur(edge,0.9)*2.2,0,1)
n1=fnoise(2.6,31); n2=fnoise(1.5,32); n3=fnoise(3.2,33); nf=fnoise(1.0,34)
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(hx): return np.array([int(hx[i:i+2],16) for i in (1,3,5)],np.float32)
# growth bands inside each grain (amethyst grows in zones that follow the crystal's outline)
bw=bandw[cid]
zb=0.5+0.5*np.cos(2*np.pi*(band/bw+1.2*(n2-0.5)))
t=np.clip(0.55*tone[cid]+0.6*(n1-0.5)+0.25,0,1)
c=lerp(col('#1f0839'),col('#5a1f98'),np.clip(t*1.7,0,1))
c=lerp(c,col('#9d6bdc'),np.clip(t*1.7-0.7,0,1))
c=c*(0.93+0.1*zb[...,None]*np.clip(1-tip_*1.5,0,1)[...,None])    # faint bands, mostly near each grain's outline
cloud=fnoise(2.2,35)
c=c*(0.78+0.44*cloud[...,None])                                  # clouding inside the stone
c=lerp(c*0.7,c,np.clip(tip_*3,0,1))                              # darker rim at each grain's edge (its tip zone)
milky=np.clip((n3-0.72)*4,0,1)*np.clip((tone[cid]-0.55)*3,0,1)
c=lerp(c,col('#d9c8ef'),milky*0.65)                             # milky quartz patches
c=0.62*c+0.38*blur(c,6)                                          # depth: polished stone shows what lies under
ev=fnoise(2.0,36)
c=lerp(c,col('#e4d6f4'),edge*np.clip((ev-0.35)*1.6,0,1)*0.5)   # thin pale quartz lines between grains (some)
c=lerp(c,col('#14061f'),edge*np.clip((0.4-ev)*2.5,0,1)*0.5)    # and some dark ones
# fine polish scratches (straight, faint, random directions)
scr=np.zeros((N,N),np.float32); r2=np.random.default_rng(41)
for i in range(160):
    x0,y0=r2.random(2)*N; a=r2.random()*np.pi; L=40+r2.random()*260
    tt=np.linspace(0,L,int(L*1.5)); xs=((x0+np.cos(a)*tt)%N).astype(int); ys=((y0+np.sin(a)*tt)%N).astype(int)
    scr[ys,xs]=np.maximum(scr[ys,xs],0.3+0.7*r2.random())
scr=np.clip(blur(scr,0.6)*1.6,0,1)
c=lerp(c,col('#cbb8e6'),scr*0.09)
c=c*(0.96+0.08*nf[...,None])
# flat, polished: height only has the faint grain lines and scratches
h=0.8-0.25*edge-0.08*scr+0.02*(nf-0.5)
h=(h-h.min())/(h.max()-h.min())
s=1.2
gx=(np.roll(h,-1,1)-np.roll(h,1,1))*0.5*s; gy=(np.roll(h,-1,0)-np.roll(h,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
rough=0.05+0.04*nf+0.25*edge+0.2*scr+0.1*milky
ao=1-0.12*edge
def save(a,name,mode):
    Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'amethyst_{name}.png')
save(c,'albedo','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
