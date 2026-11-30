# (2026-11-30, owner 16:51 "lets try the Amethyst Geode one") The Amethyst Block's textures, made by FlameKit (not game
# art): a seamless (tileable) 1024 px faceted purple crystal. Writes amethyst_{albedo,normal,roughness,height,ao}.png.
# Each facet is a tilted plane (its own height and slope), grooves between facets; the normal map comes from the height.
import numpy as np
from PIL import Image
N=1024; K=70
def fnoise(beta, seed, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return (z-z.min())/(z.max()-z.min())
r=np.random.default_rng(31); pts=r.random((K,2))*N
y,x=np.mgrid[0:N,0:N].astype(float)
d1=np.full((N,N),1e9); idx=np.zeros((N,N),int); ddx=np.zeros((N,N)); ddy=np.zeros((N,N))
for i,(px,py) in enumerate(pts):
    dx=(x-px+N/2)%N-N/2; dy=(y-py+N/2)%N-N/2; d=np.hypot(dx,dy)
    m=d<d1; idx=np.where(m,i,idx); ddx=np.where(m,dx,ddx); ddy=np.where(m,dy,ddy); d1=np.where(m,d,d1)
# the true distance to the nearest facet edge: to the bisector with each other point (wrapping)
edge=np.full((N,N),1e9)
for j,(qx,qy) in enumerate(pts):
    px=pts[idx,0]; py=pts[idx,1]
    vx=(qx-px+N/2)%N-N/2; vy=(qy-py+N/2)%N-N/2; L=np.hypot(vx,vy)
    ok=(idx!=j)&(L>1e-6)
    # pixel relative to its own point is (ddx,ddy); distance to the bisector = L/2 - projection on v
    dist=L/2-(ddx*vx+ddy*vy)/np.maximum(L,1e-6)
    edge=np.where(ok,np.minimum(edge,dist),edge)
edge=np.maximum(edge,0)
fac=np.random.default_rng(5).random(K); tilt=np.random.default_rng(6).normal(size=(K,2))*0.45
n1=fnoise(2.0,32); n2=fnoise(3.6,33)
# height: per facet a tilted plane, grooves between facets, a little fine noise
h=0.55+0.25*fac[idx]+(tilt[idx,0]*ddx+tilt[idx,1]*ddy)/N*2.2
groove=np.clip(edge/6,0,1)**0.7
h=h*(0.25+0.75*groove)+0.03*(n1-0.5)
h=(h-h.min())/(h.max()-h.min())
# normal from height (wrapping, so it tiles)
s=9.0
gx=(np.roll(h,-1,1)-np.roll(h,1,1))*0.5*s; gy=(np.roll(h,-1,0)-np.roll(h,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(hx): return np.array([int(hx[i:i+2],16) for i in (1,3,5)],float)
alb=lerp(col('#3a1c5c'),col('#a678e0'),0.5*fac[idx]+0.35*n1+0.15*n2)
alb=lerp(alb,col('#efe2ff'),np.exp(-edge**2/10)*0.6)          # pale rims along the facet edges
alb=lerp(alb,col('#1c0d2c'),(1-groove)*0.55)                    # dark seams
alb=lerp(alb,col('#d8c2ff'),np.clip((n2-0.78)*3,0,1)*0.35)      # milky patches
rough=0.18+0.10*n1+0.45*(1-groove)                              # glossy facets, rough seams
ao=0.55+0.45*groove**0.5
def save(a,name,mode):
    Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'amethyst_{name}.png')
save(alb,'albedo','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
