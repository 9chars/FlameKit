# (2026-11-30, owner 17:37 "make the Ember Obsidian one, but make the "Ember" part colored like Amethyst... call it
# Amethyst Obsidian Block") FlameKit's own seamless 1024 px textures: black volcanic glass broken into plates, the cracks
# between them glowing amethyst purple. Writes amethyst_obsidian_{albedo,normal,roughness,height,ao,emissive}.png.
import numpy as np
from PIL import Image
N=1024; K=38
def fnoise(beta, seed, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return (z-z.min())/(z.max()-z.min())
r=np.random.default_rng(1); pts=r.random((K,2))*N
y,x=np.mgrid[0:N,0:N].astype(float)
# warp the plates a little so the cracks wander (warp periodic, so it still tiles)
wx=(fnoise(4.0,41)-0.5)*40; wy=(fnoise(4.0,42)-0.5)*40
X=(x+wx)%N; Y=(y+wy)%N
d1=np.full((N,N),1e9); idx=np.zeros((N,N),int); ddx=np.zeros((N,N)); ddy=np.zeros((N,N))
for i,(px,py) in enumerate(pts):
    dx=(X-px+N/2)%N-N/2; dy=(Y-py+N/2)%N-N/2; d=np.hypot(dx,dy)
    m=d<d1; idx=np.where(m,i,idx); ddx=np.where(m,dx,ddx); ddy=np.where(m,dy,ddy); d1=np.where(m,d,d1)
edge=np.full((N,N),1e9)
for j,(qx,qy) in enumerate(pts):
    px=pts[idx,0]; py=pts[idx,1]
    vx=(qx-px+N/2)%N-N/2; vy=(qy-py+N/2)%N-N/2; L=np.hypot(vx,vy)
    ok=(idx!=j)&(L>1e-6)
    edge=np.where(ok,np.minimum(edge,L/2-(ddx*vx+ddy*vy)/np.maximum(L,1e-6)),edge)
edge=np.maximum(edge,0)
n1=fnoise(2.2,2); n2=fnoise(1.6,3); n3=fnoise(3.0,4)
width=2.2+3.0*n2                                   # cracks wider in places
crack=np.exp(-(edge/width)**2)                     # 1 in a crack
heat=crack*(0.55+0.9*n3)                           # how bright the glow is along it
halo=np.exp(-(edge/(width*5))**2)*(0.25+0.5*n3)    # a soft glow beside the brighter cracks
plate=np.random.default_rng(7).random(K)[idx]
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(h): return np.array([int(h[i:i+2],16) for i in (1,3,5)],float)
alb=lerp(col('#0b0910'),col('#272133'),0.35*plate+0.65*n1**1.6)    # black glass, faintly violet
alb=lerp(alb,col('#3a1d5e'),np.clip(halo,0,1)*0.6)                    # violet tint near the cracks
alb=lerp(alb,col('#8a4fd0'),np.clip(heat,0,1))                        # amethyst cracks
alb=lerp(alb,col('#e7d2ff'),np.clip(heat-0.8,0,1)*2.5)                # hottest bits pale
emis=lerp(np.zeros((N,N,3)),col('#5a2aa0'),np.clip(halo,0,1)*0.55)
emis=lerp(emis,col('#9b5cff'),np.clip(heat*1.1,0,1))
emis=lerp(emis,col('#f0e0ff'),np.clip(heat-0.85,0,1)*3)
# height: plates flat with a slight dome, cracks sunk
h=0.75+0.12*plate-0.08*np.clip(d1/90,0,1)+0.02*(n1-0.5)
h=h-0.55*crack
h=(h-h.min())/(h.max()-h.min())
s=7.0
gx=(np.roll(h,-1,1)-np.roll(h,1,1))*0.5*s; gy=(np.roll(h,-1,0)-np.roll(h,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
rough=0.08+0.08*n1+0.6*crack                       # glassy plates, rough cracks
ao=1-0.55*crack
def save(a,name,mode): Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'amethyst_obsidian_{name}.png')
save(alb,'albedo','RGB'); save(emis,'emissive','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
