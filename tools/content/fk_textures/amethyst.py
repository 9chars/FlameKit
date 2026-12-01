# (2026-11-30, owner 16:51 "lets try the Amethyst Geode one") The Amethyst Block's textures, made by FlameKit (not game
# art): a seamless (tileable) faceted purple crystal. Writes amethyst_{albedo,normal,roughness,height,ao}.png.
# 19:49 owner: "apply similar improvements [as the Amethyst Obsidian] ... A lot more cracks. even more than the Amethyst
# Obsidian Block ... make the dark and light purples contrast more": 2048 px, 230 facets (Obsidian has 120), slightly
# warped so the fractures look natural, crack width following noise, a dense second net of fine cracks inside the
# facets, facets from deep violet to pale lilac with a light gradient across each one (its tilt), grain.
# Each facet is a tilted plane (its own height and slope), grooves between facets; the normal map comes from the height.
import numpy as np
from PIL import Image
N=2048; K=230
def fnoise(beta, seed, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return ((z-z.min())/(z.max()-z.min())).astype(np.float32)
def voronoi2(k, seed, X, Y):     # d2-d1 of a second, smaller net (fine cracks)
    r=np.random.default_rng(seed); pts=r.random((k,2))*N
    d1=np.full((N,N),1e9,np.float32); d2=np.full((N,N),1e9,np.float32)
    for px,py in pts:
        dx=(X-px+N/2)%N-N/2; dy=(Y-py+N/2)%N-N/2; d=np.hypot(dx,dy).astype(np.float32)
        d2=np.minimum(d2,np.maximum(d,d1)); d1=np.minimum(d1,d)
    return d2-d1
y,x=np.mgrid[0:N,0:N].astype(np.float32)
wx=(fnoise(4.0,51)-0.5)*40; wy=(fnoise(4.0,52)-0.5)*40
X=(x+wx)%N; Y=(y+wy)%N
r=np.random.default_rng(31); pts=(r.random((K,2))*N).astype(np.float32)
d1=np.full((N,N),1e9,np.float32); idx=np.zeros((N,N),np.int32); ddx=np.zeros((N,N),np.float32); ddy=np.zeros((N,N),np.float32)
for i,(px,py) in enumerate(pts):
    dx=(X-px+N/2)%N-N/2; dy=(Y-py+N/2)%N-N/2; d=np.hypot(dx,dy)
    m=d<d1; idx=np.where(m,i,idx); ddx=np.where(m,dx,ddx); ddy=np.where(m,dy,ddy); d1=np.where(m,d,d1)
# the true distance to the nearest facet edge: to the bisector with each other point (wrapping)
edge=np.full((N,N),1e9,np.float32)
PX=pts[idx,0]; PY=pts[idx,1]
for j,(qx,qy) in enumerate(pts):
    vx=(qx-PX+N/2)%N-N/2; vy=(qy-PY+N/2)%N-N/2; L=np.hypot(vx,vy)
    dist=L/2-(ddx*vx+ddy*vy)/np.maximum(L,1e-6)
    edge=np.where((idx!=j)&(L>1e-6),np.minimum(edge,dist),edge)
del PX,PY
edge=np.maximum(edge,0)
fac=np.random.default_rng(5).random(K).astype(np.float32); tilt=(np.random.default_rng(6).normal(size=(K,2))*0.45).astype(np.float32)
n1=fnoise(2.0,32); n2=fnoise(3.6,33); n3=fnoise(1.6,34); nf=fnoise(1.2,35); n4=fnoise(2.6,36)
# cracks between facets: width follows noise
ew=edge+(n3-0.5)*3
crack=np.exp(-((np.maximum(ew,0)**2)/(3+5*n1))**1.6)
groove=np.clip(edge/5,0,1)**0.7
# fine cracks inside the facets (a dense second net, more of it than on the Obsidian)
fe=voronoi2(900,9,(x+wy*0.7)%N,(y+wx*0.7)%N)
fine=np.exp(-((fe+(nf-0.5)*3)**2/2.0)**1.4)*np.clip((n4-0.35)*2.0,0,1)
# height: per facet a tilted plane, grooves between facets, fine cracks, a little noise
slope=(tilt[idx,0]*ddx+tilt[idx,1]*ddy)/N*4.5
h=0.55+0.25*fac[idx]+slope
h=h*(0.25+0.75*groove)-0.06*fine+0.02*(nf-0.5)
h=(h-h.min())/(h.max()-h.min())
s=9.0
gx=(np.roll(h,-1,1)-np.roll(h,1,1))*0.5*s; gy=(np.roll(h,-1,0)-np.roll(h,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(hx): return np.array([int(hx[i:i+2],16) for i in (1,3,5)],np.float32)
# facet colour: deep violet to pale lilac (strong contrast), lit across each facet by its tilt
lit=np.clip(0.5+slope*3.0,0,1)
t=np.clip(0.75*fac[idx]**1.3+0.35*(lit-0.5)+0.2*(n1-0.5)+0.1*(n2-0.5),0,1)
alb=lerp(col('#1d0b36'),col('#5b2a96'),np.clip(t*2,0,1))
alb=lerp(alb,col('#c9a4ff'),np.clip(t*2-1,0,1))
alb=alb*(0.88+0.24*nf[...,None])                                 # grain
alb=lerp(alb,col('#e6d4ff'),np.clip((n2-0.8)*3,0,1)*0.3)          # milky patches
alb=lerp(alb,col('#0e0519'),np.clip(fine,0,1)*0.55)               # fine cracks: dark lines
alb=lerp(alb,col('#e9dcff'),np.exp(-((edge-2.5)/1.6)**2)*0.75*(0.5+0.5*n3))  # pale bright rim along the facet edges
alb=lerp(alb,col('#0b0414'),np.clip(crack,0,1)*0.9)               # dark crack seams
rough=0.14+0.08*n1+0.5*np.clip(crack,0,1)+0.2*np.clip(fine,0,1)  # glossy facets, rough cracks
ao=0.55+0.45*groove**0.5-0.15*np.clip(fine,0,1)
def save(a,name,mode):
    Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'amethyst_{name}.png')
save(alb,'albedo','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
