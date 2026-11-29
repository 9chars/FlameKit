import numpy as np
from PIL import Image, ImageFilter
cin=np.array(Image.open('/tmp/kfc/ic_cinder.png').convert('RGBA')).astype(float)/255
lav=np.array(Image.open('/tmp/kfc/lava_alb.png').convert('RGB')).astype(float)/255
def make(scale=1.0, crack_gain=1.0, glow=0.6, out='v.png'):
    a=cin[...,3]; lum=cin[...,:3].mean(2)
    # shading normalised over the rock
    m=a>0.5; s=lum/np.percentile(lum[m],85); s=np.clip(s,0,1.4)
    # lava texture on the rock (scaled, tiled)
    h=512; yy,xx=np.mgrid[0:h,0:h]
    tx=((xx*scale)%512).astype(int); ty=((yy*scale)%512).astype(int)
    t=lav[ty,tx]
    crack=np.clip((t[...,0]-np.maximum(t[...,1],t[...,2])*0.9-0.08)*3.2*crack_gain,0,1)
    crack=np.array(Image.fromarray((crack*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(0.8))).astype(float)/255
    rock=np.stack([0.09,0.075,0.07],0)[None,None,:]*(0.55+0.9*s[...,None])+t*0.25
    hot=np.array([1.0,0.62,0.12]); core=np.array([1.0,0.9,0.45])
    c=crack[...,None]
    col=rock*(1-c)+ (hot*(1-c**2)+core*c**2)*c
    # glow: blurred crack light added
    g=np.array(Image.fromarray((crack*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(9))).astype(float)/255
    col=col+g[...,None]*np.array([0.9,0.35,0.05])*glow
    col=np.clip(col,0,1)
    img=np.dstack([col,a]); Image.fromarray((img*255).astype(np.uint8),'RGBA').save(out)
make(1.0,1.0,0.6,'v1.png'); make(1.4,1.3,0.9,'v2.png'); make(0.8,0.8,0.4,'v3.png')
sheet=Image.new('RGB',(3*260,260),(60,60,60))
for k,n in enumerate(['v1','v2','v3']):
    im=Image.open(n+'.png').resize((256,256),Image.LANCZOS); bg=Image.new('RGBA',(256,256),(60,60,60,255)); bg.alpha_composite(im); sheet.paste(bg.convert('RGB'),(k*260,0))
sheet.save('sheet.png')
