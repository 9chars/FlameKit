exec(open('logo4.py').read().split('out=[]')[0])
import math
S=(900,640); cx,cy,R,hole_r=450,210,170,112
# static parts: nut (rounded) and wordmark
nut=nut_emblem(S,cx,cy,R,hole_r,STEEL,rounded=True)
static_nut=nut[:2]   # metal + inner shadow ring (flame parts come after)
fs=hole_r*2.05/100; ox,oy=cx-50*fs+4,cy+hole_r*0.68-98*fs
tw=width('Flame',(cardo,150),0)+150*0.04+width('Kit',(cardo,150),0)
wm,_=wordmark2(S,((900-tw)/2,410),150,STEEL)
W,H=S
def flame_frame(t):
    # each layer gets its own gentle sway (more at the top), a small height pulse, and the core brightens and dims
    yy,xx=np.mgrid[0:H,0:W].astype(float)
    rgb=np.zeros((H,W,3)); a=np.zeros((H,W))
    base_y=oy+98*fs
    layers=[(outer,np.array([0.86,0.24,0.05]),np.array([1.0,0.55,0.12]),1.0,0.0),
            (mid,np.array([1.0,0.50,0.08]),np.array([1.0,0.78,0.25]),1.3,1.7),
            (inner,np.array([1.0,0.86,0.45]),np.array([1.0,0.97,0.82]),1.6,3.1)]
    for pts,top,bot,amp,ph in layers:
        m=shape(pts,S,fs,(ox,oy))
        h=np.clip((base_y-yy)/(98*fs),0,1)               # 0 at the base, 1 at the tip
        sway=(math.sin(2*math.pi*(t+ph/6.28))*3.2+math.sin(2*math.pi*(2*t+ph))*1.6)*amp*h**1.6
        stretch=1+0.035*math.sin(2*math.pi*(t*2+ph/3))*h  # the tip reaches up and back
        sy=base_y-(base_y-yy)/stretch
        m=ndimage.map_coordinates(m,[sy,xx-sway],order=1,mode='constant')
        tcol=np.clip((yy-oy)/(98*fs),0,1)[...,None]
        col=top*(1-tcol)+bot*tcol
        if pts is inner:
            k=0.5+0.5*math.sin(2*math.pi*(3*t+0.4)); col=col*(1-0.25*k)+np.array([1.0,0.80,0.35])*0.25*k
        rgb=rgb*(1-m[...,None])+col*m[...,None]; a=np.maximum(a,m)
    g=ndimage.gaussian_filter(a,24)*(0.60+0.12*math.sin(2*math.pi*(2*t+0.9)))
    return [(np.ones((H,W,3))*np.array([1.0,0.45,0.1]),np.clip(g,0,1)),(rgb,a)]
N=30
frames=[]
for i in range(N):
    parts=static_nut+flame_frame(i/N)+wm
    rgb,a=compose(S,parts)
    im=Image.fromarray((np.dstack([np.clip(rgb,0,1),a])*255).astype(np.uint8),'RGBA')
    bg=Image.new('RGBA',S,(0,0,0,255)); bg.alpha_composite(im); frames.append(bg.convert('RGB'))
    if i==0: im.save('v3_frame0.png')
for i,f in enumerate(frames): f.save('fr_%02d.png'%i)
frames[0].save('flicker.gif',save_all=True,append_images=frames[1:],duration=50,loop=0)
