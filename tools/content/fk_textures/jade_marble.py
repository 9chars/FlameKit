# (2026-11-30, owner 20:29 "I think a Jade Marble Block would be a good next one to try"; 20:33 "Polished, like the
# Amethyst") The Jade Marble Block's textures, made by FlameKit (not game art): seamless (tileable) 2048 px, a flat,
# polished slab of jade-green marble: deep to light jade with soft clouding, pale veins (ridged noise on warped space:
# a few bold ones, many fine ones branching off), a little dark mottling, depth (a blurred copy under the sharp colour),
# faint polish scratches. Flat normal, glossy. Writes jade_marble_{albedo,normal,roughness,height,ao}.png.
import numpy as np
from PIL import Image
N=2048
FMIN=4   # (23:53 owner "I can still see the pattern" when tiled) no feature bigger than a quarter of the texture:
         # every noise is high-passed below FMIN cycles per tile, so no one big patch or curve marks each tile
def fnoise(beta, seed, n=N, fmin=None):
    fmin=FMIN if fmin is None else fmin
    r=np.random.default_rng(seed); f=np.fft.fftfreq(n)[:,None]**2+np.fft.fftfreq(n)[None,:]**2; f[0,0]=1
    hp=(np.sqrt(f)*n>=fmin).astype(float)
    z=np.fft.ifft2(np.fft.fft2(r.normal(size=(n,n)))*f**(-beta/4)*hp).real
    return ((z-z.min())/(z.max()-z.min())).astype(np.float32)
def blur(a, s):   # periodic gaussian blur (tiles)
    f=np.fft.fftfreq(N)[:,None]**2+np.fft.fftfreq(N)[None,:]**2
    if a.ndim==3: return np.dstack([blur(a[...,i],s) for i in range(a.shape[2])])
    return np.fft.ifft2(np.fft.fft2(a)*np.exp(-2*np.pi**2*s*s*f)).real.astype(np.float32)
def warp(a, wx, wy):  # sample a (periodic) at (x+wx, y+wy), bilinear
    y,x=np.mgrid[0:N,0:N].astype(np.float32); X=(x+wx)%N; Y=(y+wy)%N
    x0=np.floor(X).astype(np.int32); y0=np.floor(Y).astype(np.int32); fx=X-x0; fy=Y-y0; x1=(x0+1)%N; y1=(y0+1)%N
    return (a[y0,x0]*(1-fx)*(1-fy)+a[y0,x1]*fx*(1-fy)+a[y1,x0]*(1-fx)*fy+a[y1,x1]*fx*fy).astype(np.float32)
def ridge(beta, seed, wamp, wseed, sharp, detail=0.06):
    """Veins: the zero line of a smooth noise plus a little finer noise (ragged, not drawn), on warped space (marble's
    folded look), as bright lines whose width and strength change along them."""
    z=fnoise(beta,seed)-0.5
    z=z+detail*(fnoise(3.0,seed+100)-0.5)
    wx=(fnoise(4.4,wseed)-0.5)*wamp; wy=(fnoise(4.4,wseed+1)-0.5)*wamp
    z=warp(z,wx,wy)
    g=np.hypot(np.roll(z,-1,1)-np.roll(z,1,1),np.roll(z,-1,0)-np.roll(z,1,0))*0.5+1e-5
    g=blur(g,3)+1e-5
    d=np.abs(z)/g                       # about the distance in pixels to the zero line
    w=sharp*(0.35+1.3*fnoise(3.4,seed+200))       # width along the vein
    k=np.clip(0.25+1.1*fnoise(3.0,seed+300),0,1)   # strength along the vein
    return (np.exp(-(d/w)**2)*k).astype(np.float32), d
def lerp(a,b,t): t=np.clip(t,0,1)[...,None]; return a*(1-t)+b*t
def col(hx): return np.array([int(hx[i:i+2],16) for i in (1,3,5)],np.float32)
n1=fnoise(2.6,1); n2=fnoise(3.2,2); n3=fnoise(1.8,3); nf=fnoise(1.0,4)
# base: deep to light jade, soft clouds
t=np.clip(0.4*n1+0.3*(n2-0.5)+0.22,0,1)   # (23:51 owner: no strong pattern when tiled: flatter large-scale tone)
c=lerp(col('#0b2e1f'),col('#1f6a48'),np.clip(t*1.6,0,1))
c=lerp(c,col('#5fae86'),np.clip(t*1.6-0.75,0,1)*0.9)
c=c*(0.88+0.24*n3[...,None])
# dark mottling
mot=np.clip((fnoise(2.0,5)-0.62)*3,0,1)
c=lerp(c,col('#06180f'),mot*0.3)
# veins: bold ones (with a soft halo), fine ones, hair-fine ones in some areas
v1,d1=ridge(5.0,11,240,12,3.2,0.05)
v2,_=ridge(4.6,21,180,22,1.6,0.06)
v3,_=ridge(4.2,31,120,32,1.0,0.08)
v4,_=ridge(4.4,41,160,42,8.0,0.03)   # broad soft bands
halo=np.exp(-(d1/16)**2)*np.clip(v1*3,0,1)**0.3
m2=np.clip((fnoise(3.0,6)-0.25)*2.2,0,1); m3=np.clip((fnoise(3.0,7)-0.35)*2.5,0,1)
c=lerp(c,col('#8fd1ad'),halo*0.08)
c=lerp(c,col('#6fbf95'),v4*0.2)
c=0.6*c+0.4*blur(c,7)                                 # depth: polished stone shows what lies under
c=lerp(c,col('#a9d9bd'),v1*0.3)   # (23:51) the bold veins toned down: they made the repeating pattern
c=lerp(c,col('#cdebd8'),v2*m2*0.6)
c=lerp(c,col('#bfe3cc'),v3*m3*0.55)
# faint polish scratches
scr=np.zeros((N,N),np.float32); r2=np.random.default_rng(41)
for i in range(160):
    x0,y0=r2.random(2)*N; a=r2.random()*np.pi; L=40+r2.random()*260
    tt=np.linspace(0,L,int(L*1.5)); xs=((x0+np.cos(a)*tt)%N).astype(int); ys=((y0+np.sin(a)*tt)%N).astype(int)
    scr[ys,xs]=np.maximum(scr[ys,xs],0.3+0.7*r2.random())
scr=np.clip(blur(scr,0.6)*1.6,0,1)
c=lerp(c,col('#bfe0cc'),scr*0.08)
c=c*(0.97+0.06*nf[...,None])
veins=np.clip(v1+v2*m2*0.7+v3*m3*0.5,0,1)
# flat, polished: the veins very slightly proud (they are harder), scratches
h=0.5+0.04*veins-0.05*scr+0.01*(nf-0.5)
h=(h-h.min())/(h.max()-h.min())
s=0.8
gx=(np.roll(h,-1,1)-np.roll(h,1,1))*0.5*s; gy=(np.roll(h,-1,0)-np.roll(h,1,0))*0.5*s
nz=1/np.sqrt(gx**2+gy**2+1); nx=-gx*nz; ny=-gy*nz
rough=0.05+0.04*nf+0.08*veins+0.2*scr
ao=1-0.05*mot
def save(a,name,mode):
    Image.fromarray(np.clip(a,0,255).astype(np.uint8),mode).save(f'jade_marble_{name}.png')
save(c,'albedo','RGB')
save(np.dstack([(nx+1)*127.5,(ny+1)*127.5,(nz+1)*127.5]),'normal','RGB')
save(rough*255,'roughness','L'); save(h*255,'height','L'); save(ao*255,'ao','L')
print('ok')
