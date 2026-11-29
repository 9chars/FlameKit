import numpy as np, random
from PIL import Image, ImageDraw, ImageFilter
random.seed(7)
S=512
img=Image.new('L',(S,S),0); d=ImageDraw.Draw(img)
def bez(p0,p1,p2,p3,n=40):
    out=[]
    for i in range(n+1):
        t=i/n; u=1-t
        out.append((u**3*p0[0]+3*u*u*t*p1[0]+3*u*t*t*p2[0]+t**3*p3[0], u**3*p0[1]+3*u*u*t*p1[1]+3*u*t*t*p2[1]+t**3*p3[1]))
    return out
outer = bez((262,52),(300,140),(400,190),(392,300)) + bez((392,300),(388,400),(330,460),(256,462))[1:] + bez((256,462),(176,462),(118,400),(120,310))[1:] + bez((120,310),(122,240),(170,200),(186,150))[1:] + bez((186,150),(200,190),(208,215),(222,226))[1:] + bez((222,226),(220,160),(236,100),(262,52))[1:]
inner = bez((262,250),(284,300),(330,330),(318,385)) + bez((318,385),(310,420),(285,432),(256,432))[1:] + bez((256,432),(222,432),(196,410),(196,378))[1:] + bez((196,378),(196,330),(240,310),(262,250))[1:]
def rough_line(pts,width):
    for i in range(len(pts)-1):
        w=width*(0.8+0.4*random.random())
        x0,y0=pts[i]; x1,y1=pts[i+1]
        j=lambda: random.uniform(-2.5,2.5)
        d.line([(x0+j(),y0+j()),(x1+j(),y1+j())],fill=255,width=int(w))
        d.ellipse([x1-w/2,y1-w/2,x1+w/2,y1+w/2],fill=255)
rough_line(outer,30); rough_line(inner,24)
a=np.array(img).astype(float)/255
noise=np.array(Image.effect_noise((S,S),60).filter(ImageFilter.GaussianBlur(1.2))).astype(float)/255
streak=np.clip((noise-0.25)*3,0,1)
a=np.clip(a*(0.55+0.45*streak),0,1)
a=np.array(Image.fromarray((a*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(0.8))).astype(float)/255
a=np.clip((a-0.15)*1.6,0,1)
rgba=np.dstack([np.full((S,S),245),np.full((S,S),245),np.full((S,S),240),a*255]).astype(np.uint8)
Image.fromarray(rgba,'RGBA').save('flamekit_tab.png')
s=Image.new('RGBA',(3*140,140),(90,60,40,255))
U='/mnt/user-data/uploads/enshrouded mod shit/claude_scratch/icons_src/'
for k,n in enumerate(['tab_essentials','tab_blocks']):
    s.alpha_composite(Image.frombytes('RGBA',(128,128),open(U+n+'.rgba','rb').read()),(k*140+6,6))
s.alpha_composite(Image.open('flamekit_tab.png').resize((128,128),Image.LANCZOS),(2*140+6,6))
s.save('tabs2.png')
