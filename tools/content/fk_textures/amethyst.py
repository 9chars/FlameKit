# (2026-11-30, owner 16:51 "lets try the Amethyst Geode one") The Amethyst Block's textures, made by FlameKit (not game
# art): seamless (tileable) 2048 px. Writes amethyst_{albedo,normal,roughness,height,ao}.png.
# 19:57 owner: "anyway you can make it look more realistic? like this photo" (an amethyst geode): a bed of many small
# pointed crystals (druzy), each a pyramid with flat facets (the true distance to its cell's edges), three sizes, the
# bigger ones poking out of the smaller; deep purple with lighter tips and edges, near-black gaps with dark grey
# specks, facets shaded by a light from the upper left, and a few facets that flash white (as in the photo).
import numpy as np
from PIL import Image
N=2048
def fnoise(beta, seed, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return ((z-z.min())/(z.max()-z.min())).astype(np.float32)
def blur(a, s):   # periodic gaussian blur (tiles)
    f=np.fft.fftfreq(N)[:,None]**2+np.fft.fftfreq(N)[None,:]**2
    return np.fft.ifft2(np.fft.fft2(a)*np.exp(-2*np.pi**2*s*s*f)).real.astype(np.float32)
y,x=np.mgrid[0:N,0:N].astype(np.float32)
# Crystals: thousands of separate hexagonal points (a six-faced pyramid each, its apex leaning a little), sizes from
# small to large (many small, few big), overlapping; where they overlap the higher one shows (bigger ones stand taller).
rng=np.random.default_rng(11)
H=np.zeros((N,N),np.float32); tone=np.zeros((N,N),np.float32); glint=np.zeros((N,N),np.float32)
tipness=np.zeros((N,N),np.float32)
ang6=np.arange(6)*np.pi/3
for k in range(24000):
    R=float(np.clip(4+rng.pareto(2.0)*8,4,42))
    cx,cy=rng.random(2)*N; th=rng.random()*np.pi/3
    lean=rng.normal(size=2)*0.28*R; Ht=R*(0.9+0.5*rng.random())
    r=int(R*1.6+abs(lean).max())+2
    ix=(np.arange(int(cx)-r,int(cx)+r+1))%N; iy=(np.arange(int(cy)-r,int(cy)+r+1))%N
    px=np.arange(int(cx)-r,int(cx)+r+1,dtype=np.float32)[None,:]-cx-lean[0]
    py=np.arange(int(cy)-r,int(cy)+r+1,dtype=np.float32)[:,None]-cy-lean[1]
    st=1+0.6*rng.random(); ax=rng.random()*np.pi; ca,sa=np.cos(ax),np.sin(ax)   # stretched along a random axis
    u=px*ca+py*sa; v=-px*sa+py*ca; u=u/st; px2=u*ca-v*sa; py2=u*sa+v*ca
    hexd=np.max([px2*np.cos(t+th)+py2*np.sin(t+th) for t in ang6],axis=0)   # distance in the hexagon's norm
    tip=1-hexd/R; h=np.where(tip>0,Ht*tip,-1).astype(np.float32)
    sub=np.ix_(iy,ix); old=H[sub]; m=h>old
    if not m.any(): continue
    H[sub]=np.where(m,h,old)
    tone[sub]=np.where(m,rng.random(),tone[sub]); glint[sub]=np.where(m,rng.random(),glint[sub])
    tipness[sub]=np.where(m,np.clip(tip,0,1),tipness[sub])
H=np.maximum(H,0)+0.01*(fnoise(1.2,80)-0.5)
h=(H-H.min())/(H.max()-H.min())
Hp=H
# normals (from the height, wrapping)
s=1.0   # H is in pixels already
gx=(np.roll(Hp,-1,1)-np.roll(Hp,1,1))*0.5*s; gy=(np.roll(Hp,-1,0)-np.roll(Hp,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
# light from the upper left, and the view straight on
Lx,Ly,Lz=-0.45,-0.55,0.70; l=np.sqrt(Lx*Lx+Ly*Ly+Lz*Lz); Lx/=l; Ly/=l; Lz/=l
# (nx, ny, nz) are in image directions (y down), so is the light
diff=np.clip(nx*Lx+ny*Ly+nz*Lz,0,1)
hx,hy,hz=Lx,Ly,Lz+1; hl=np.sqrt(hx*hx+hy*hy+hz*hz); hx/=hl; hy/=hl; hz/=hl
spec=np.clip(nx*hx+ny*hy+nz*hz,0,1)
ao=np.clip(1-(blur(h,10)-h)*3.0,0,1)**1.2
cav=np.clip((h-blur(h,30))*3+0.6,0,1)                 # gaps dark, tips light
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(hx): return np.array([int(hx[i:i+2],16) for i in (1,3,5)],np.float32)
n1=fnoise(2.4,81); n2=fnoise(1.4,82)
# crystal body: from deep violet to vivid purple per crystal and by area; tips and edges paler (lavender)
t=np.clip(0.45*tone+0.75*(n1-0.5)+0.3,0,1)
body=lerp(col('#22073f'),col('#7a2ec4'),t)
body=lerp(body,col('#a982dc'),np.clip((tone-0.88)*8,0,1)*0.55)     # a few milky, paler crystals
body=lerp(body*0.6,body,np.clip(tipness*2,0,1))                    # darker toward the base
zone=fnoise(2.8,84)
body=body*(0.55+0.75*zone[...,None])                               # deeper and brighter areas, as in the photo
body=lerp(body,col('#a874e6'),np.clip(tipness*1.6-0.7,0,1)*0.5)   # paler near the tips
alb=body*(0.45+0.95*diff[...,None])*(0.5+0.5*cav[...,None])
# gaps: near-black with dark grey specks (inclusions)
gap=np.clip(1-cav*1.4,0,1)*np.clip(1-ao,0,1)
speck=np.clip((fnoise(0.6,83)-0.55)*5,0,1)
alb=lerp(alb,col('#0b0611'),gap*0.8)
alb=lerp(alb,col('#4a4650'),speck*gap*0.7)
alb=alb*ao[...,None]
# white flashes: a few facets that face the light exactly
flash=np.clip((spec-0.93)*16,0,1)*(glint>0.8)
alb=lerp(alb,col('#f6f0ff'),flash*0.9)
alb=lerp(alb,col('#c7a6f0'),np.clip((spec-0.8)*4,0,1)*0.25)
alb=alb*(0.94+0.12*n2[...,None])
rough=0.12+0.10*n2+0.5*gap+0.15*speck*gap
def save(a,name,mode):
    Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'amethyst_{name}.png')
save(alb,'albedo','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
