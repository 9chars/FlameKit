import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
SS=4
def bez(p0,p1,p2,p3,n=60):
    out=[]
    for i in range(n+1):
        t=i/n; u=1-t
        out.append((u**3*p0[0]+3*u*u*t*p1[0]+3*u*t*t*p2[0]+t**3*p3[0], u**3*p0[1]+3*u*u*t*p1[1]+3*u*t*t*p2[1]+t**3*p3[1]))
    return out
def shape(pts,size,scale,off):
    m=Image.new('L',(size[0]*SS,size[1]*SS),0)
    ImageDraw.Draw(m).polygon([((x*scale+off[0])*SS,(y*scale+off[1])*SS) for x,y in pts],fill=255)
    return np.array(m.resize(size,Image.LANCZOS)).astype(float)/255
# flame in a 0..100 box (tip at top)
outer=(bez((52,2),(60,22),(84,34),(84,58))+bez((84,58),(84,82),(68,98),(50,98))[1:]+bez((50,98),(30,98),(16,84),(16,64))[1:]
       +bez((16,64),(16,48),(26,40),(30,28))[1:]+bez((30,28),(34,38),(38,44),(42,46))[1:]+bez((42,46),(40,30),(44,14),(52,2))[1:])
mid=(bez((54,30),(60,44),(74,52),(72,68))+bez((72,68),(71,84),(62,92),(50,92))[1:]+bez((50,92),(36,92),(28,82),(28,70))[1:]
     +bez((28,70),(28,58),(40,52),(54,30))[1:])
inner=(bez((51,56),(55,64),(62,70),(61,78))+bez((61,78),(60,86),(55,90),(50,90))[1:]+bez((50,90),(43,90),(39,85),(39,79))[1:]
       +bez((39,79),(39,70),(47,66),(51,56))[1:])
def emblem(size,scale,off):
    W,H=size
    yy=np.linspace(0,1,H)[:,None]*np.ones((1,W))
    layers=[(outer,np.array([0.86,0.24,0.05]),np.array([1.0,0.55,0.12])),
            (mid,np.array([1.0,0.50,0.08]),np.array([1.0,0.78,0.25])),
            (inner,np.array([1.0,0.86,0.45]),np.array([1.0,0.97,0.82]))]
    rgb=np.zeros((H,W,3)); a=np.zeros((H,W))
    for pts,top,bot in layers:
        m=shape(pts,size,scale,off)
        y0=off[1]; y1=off[1]+100*scale
        t=np.clip((yy*H-y0)/(y1-y0),0,1)[...,None]
        col=top*(1-t)+bot*t
        rgb=rgb*(1-m[...,None])+col*m[...,None]; a=np.maximum(a,m)
    return rgb,a
def glow(a,radius,strength,color):
    g=np.array(Image.fromarray((a*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(radius))).astype(float)/255*strength
    return g,np.array(color)
def text_mask(size,txt,font,pos,tracking=0):
    m=Image.new('L',(size[0]*SS,size[1]*SS),0); d=ImageDraw.Draw(m)
    f=ImageFont.truetype(font[0],font[1]*SS)
    x,y=pos[0]*SS,pos[1]*SS
    for ch in txt:
        d.text((x,y),ch,font=f,fill=255); x+=d.textlength(ch,font=f)+tracking*SS
    return np.array(m.resize(size,Image.LANCZOS)).astype(float)/255
def width(txt,font,tracking):
    f=ImageFont.truetype(font[0],font[1]); d=ImageDraw.Draw(Image.new('L',(1,1)))
    return sum(d.textlength(c,font=f)+tracking for c in txt)-tracking
def compose(size,parts):
    W,H=size; rgb=np.zeros((H,W,3)); a=np.zeros((H,W))
    for prgb,pa in parts:
        rgb=rgb*(1-pa[...,None])+prgb*pa[...,None]; a=a+pa*(1-a)
    return rgb,a
def save(rgb,a,name):
    Image.fromarray((np.dstack([np.clip(rgb,0,1),a])*255).astype(np.uint8),'RGBA').save(name+'.png')
    bg=Image.new('RGBA',(rgb.shape[1],rgb.shape[0]),(0,0,0,255)); bg.alpha_composite(Image.open(name+'.png')); bg.convert('RGB').save(name+'_onblack.png')
FONTS='/usr/share/fonts/truetype/google-fonts/ofl/'
import glob
cardo=glob.glob(FONTS+'cardo/*Bold*.ttf')[0]
crimson=[f for f in glob.glob(FONTS+'crimsontext/*.ttf') if 'SemiBold' in f and 'Italic' not in f][0]
mont=glob.glob(FONTS+'montserrat/Montserrat[[]wght[]].ttf')[0]
gold=lambda m,H: (np.array([1.0,0.86,0.55])*(1-np.linspace(0,1,H)[:,None,None])+np.array([0.92,0.58,0.22])*np.linspace(0,1,H)[:,None,None])*np.ones((1,m.shape[1],1))
# A: emblem left, FLAMEKIT in Cardo Bold, tracked
W,H=1400,360
er,ea=emblem((W,H),2.6,(70,50))
g,gc=glow(ea,28,0.55,[1.0,0.45,0.1])
tm=text_mask((W,H),'FLAMEKIT',(cardo,150),(380,85),tracking=14)
rgb,a=compose((W,H),[(np.ones((H,W,3))*gc,g),(er,ea),(gold(tm,H),tm)])
save(rgb,a,'logo_A')
# B: emblem centered above, FlameKit in Crimson SemiBold
W,H=1000,620
er,ea=emblem((W,H),2.8,(W/2-140,30))
g,gc=glow(ea,30,0.55,[1.0,0.45,0.1])
tw=width('FlameKit',(crimson,170),2)
tm=text_mask((W,H),'FlameKit',(crimson,170),((W-tw)/2,330),tracking=2)
rgb,a=compose((W,H),[(np.ones((H,W,3))*gc,g),(er,ea),(gold(tm,H),tm)])
save(rgb,a,'logo_B')
# C: emblem left, FLAMEKIT in Montserrat light, wide tracking, white-gold
W,H=1400,360
er,ea=emblem((W,H),2.6,(70,50))
g,gc=glow(ea,28,0.5,[1.0,0.45,0.1])
from PIL import ImageFont as _F
tm=text_mask((W,H),'FLAMEKIT',(mont,128),(390,100),tracking=30)
rgb,a=compose((W,H),[(np.ones((H,W,3))*gc,g),(er,ea),(np.ones((H,W,3))*np.array([0.96,0.92,0.84]),tm)])
save(rgb,a,'logo_C')
