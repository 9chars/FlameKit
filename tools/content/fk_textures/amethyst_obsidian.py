# (2026-11-30, owner 17:37 "make the Ember Obsidian one, but make the "Ember" part colored like Amethyst"; 19:18 "it
# needs to have more detail. A higher resolution graphic ... one that more closely matches the original texture")
# FlameKit's own seamless 2048 px textures: black volcanic glass broken into many plates, the cracks between them
# glowing amethyst purple with the sample's jagged, flaring glow (the cracks' width follows noise, and they flare into
# bright wedges where plates meet, as in the Ember Obsidian sample), fine detail on the plates (ripples, scratches,
# small inner cracks). Writes amethyst_obsidian_{albedo,normal,roughness,height,ao,emissive}.png.
import numpy as np
from PIL import Image
N=2048; K=120
def fnoise(beta, seed, n=N):
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)).real
    return ((z-z.min())/(z.max()-z.min())).astype(np.float32)
def voronoi(k, seed, X, Y):
    r=np.random.default_rng(seed); pts=r.random((k,2))*N
    d1=np.full((N,N),1e9,np.float32); d2=np.full((N,N),1e9,np.float32); idx=np.zeros((N,N),np.int32)
    for i,(px,py) in enumerate(pts):
        dx=(X-px+N/2)%N-N/2; dy=(Y-py+N/2)%N-N/2; d=np.hypot(dx,dy).astype(np.float32)
        m=d<d1; d2=np.where(m,d1,np.minimum(d2,d)); idx=np.where(m,i,idx); d1=np.where(m,d,d1)
    return d1,d2,idx
y,x=np.mgrid[0:N,0:N].astype(np.float32)
wx=(fnoise(4.0,41)-0.5)*70; wy=(fnoise(4.0,42)-0.5)*70
X=(x+wx)%N; Y=(y+wy)%N
d1,d2,idx=voronoi(K,1,X,Y)
edge=d2-d1                                         # (like the sample: flares into wedges where plates meet)
n1=fnoise(2.2,2); n2=fnoise(1.6,3); n3=fnoise(3.0,4); nf=fnoise(1.2,5); n4=fnoise(2.6,6)
crack=np.exp(-(((edge+(n1-0.5)*14)**2)/(10+14*n2))**1.6)  # jagged width, as the sample; steeper edge (19:33 "pull it in a bit and maybe a tiny sharper")
heat=np.clip(crack*(0.5+1.0*n3),0,1.6)
halo=np.exp(-(edge/(9+10*n2))**2)*(0.15+0.45*n3)   # tighter glow around the cracks (19:33)
# fine inner cracks inside the plates (a second, smaller net, faint)
e1,e2,_=voronoi(520,9,(x+wy*0.6)%N,(y+wx*0.6)%N)
fine=np.exp(-((e2-e1)+(nf-0.5)*3)**2/2.5)*np.clip((n4-0.45)*2.2,0,1)
plate=np.random.default_rng(7).random(K).astype(np.float32)[idx]
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(h): return np.array([int(h[i:i+2],16) for i in (1,3,5)],np.float32)
alb=lerp(col('#09080d'),col('#2a2336'),0.3*plate+0.5*n1**1.5+0.2*nf)  # black glass, faintly violet
alb=alb*(0.85+0.3*nf[...,None])                                        # grain
alb=lerp(alb,col('#3c1f63'),np.clip(halo,0,1)*0.55)
alb=lerp(alb,col('#7a3fc9'),np.clip(fine,0,1)*0.35)
alb=lerp(alb,col('#8d52d6'),np.clip(heat,0,1))
alb=lerp(alb,col('#efe0ff'),np.clip(heat-0.85,0,1)*2.2)
emis=lerp(np.zeros((N,N,3),np.float32),col('#4a2188'),np.clip(halo,0,1)*0.6)
emis=lerp(emis,col('#6a34b8'),np.clip(fine,0,1)*0.3)
emis=lerp(emis,col('#a060ff'),np.clip(heat*1.05,0,1))
emis=lerp(emis,col('#f4e8ff'),np.clip(heat-0.9,0,1)*2.5)
# height: plates with a slight dome and conchoidal ripples (glass breaks in shells), cracks sunk
ripple=np.sin(d1*0.11+n2*12)*0.5+0.5
h=0.72+0.1*plate-0.07*np.clip(d1/120,0,1)+0.03*ripple*(0.4+0.6*n4)+0.02*(nf-0.5)
h=h-0.5*np.clip(crack,0,1)-0.08*np.clip(fine,0,1)
h=(h-h.min())/(h.max()-h.min())
s=9.0
gx=(np.roll(h,-1,1)-np.roll(h,1,1))*0.5*s; gy=(np.roll(h,-1,0)-np.roll(h,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
rough=0.06+0.06*n1+0.05*nf+0.55*np.clip(crack,0,1)+0.15*np.clip(fine,0,1)   # glassy plates, rough cracks
ao=1-0.5*np.clip(crack,0,1)-0.15*np.clip(fine,0,1)
def save(a,name,mode): Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'amethyst_obsidian_{name}.png')
save(alb,'albedo','RGB'); save(emis,'emissive','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
