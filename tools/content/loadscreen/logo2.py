import numpy as np, math, glob
from PIL import Image, ImageDraw, ImageFont, ImageFilter
from scipy import ndimage
exec(open('logo.py').read().split('# A: emblem left')[0])  # helpers, flame shapes, fonts
def mask(draw_fn,size):
    m=Image.new('L',(size[0]*SS,size[1]*SS),0); draw_fn(ImageDraw.Draw(m),SS)
    return np.array(m.resize(size,Image.LANCZOS)).astype(float)/255
def steel(m,size,light=1.0):
    W,H=size
    ys,xs=np.nonzero(m>0.01)
    if len(ys)==0: return np.zeros((H,W,3))
    y0,y1=ys.min(),ys.max()
    t=np.clip((np.arange(H)[:,None]-y0)/max(1,y1-y0),0,1)*np.ones((1,W))
    base=(np.array([0.86,0.88,0.92])*(1-t[...,None])+np.array([0.38,0.41,0.47])*t[...,None])*light
    # bevel: lighter near top-left edges, darker bottom-right
    d=ndimage.distance_transform_edt(m>0.5)
    rim=np.clip(1-d/5,0,1)[...,None]
    sh=ndimage.shift(m,(3,3),order=1); hl=np.clip(m-sh,0,1)[...,None]
    return np.clip(base+rim*0.10+hl*0.25,0,1)
def wordmark(size,pos,font_px,tracking=0):
    # "Flame" warm gradient + "Kit" steel, mixed case, Cardo Bold
    W,H=size
    f1=text_mask(size,'Flame',(cardo,font_px),pos,tracking)
    w1=width('Flame',(cardo,font_px),tracking)+tracking+font_px*0.04
    f2=text_mask(size,'Kit',(cardo,font_px),(pos[0]+w1,pos[1]),tracking)
    warm=(np.array([1.0,0.80,0.40])*(1-np.linspace(0,1,H)[:,None,None])+np.array([0.95,0.42,0.10])*np.linspace(0,1,H)[:,None,None])*np.ones((1,W,1))
    return [(warm,f1),(steel(f2,size,1.05),f2)], w1+width('Kit',(cardo,font_px),tracking)
def save2(parts,size,name):
    rgb,a=compose(size,parts); save(rgb,a,name)

# D: flame in front of crossed hammer and wrench
W,H=1500,380; S=(W,H)
cx,cy=190,190
def tools(d,s):
    def rot(px,py,ang):
        c,sn=math.cos(ang),math.sin(ang); return (cx+px*c-py*sn)*s,(cy+px*sn+py*c)*s
    for ang in (math.radians(40),):  # wrench
        poly=[rot(-12,-150,ang),rot(12,-150,ang),rot(12,120,ang),rot(-12,120,ang)]; d.polygon(poly,fill=255)
        x,y=rot(0,-155,ang); r=40*s; d.ellipse([x-r,y-r,x+r,y+r],fill=255)
        x,y=rot(0,125,ang); r=26*s; d.ellipse([x-r,y-r,x+r,y+r],fill=255)
    ang=math.radians(-40)  # hammer
    poly=[rot(-11,-120,ang),rot(11,-120,ang),rot(11,150,ang),rot(-11,150,ang)]; d.polygon(poly,fill=255)
    poly=[rot(-55,-165,ang),rot(55,-165,ang),rot(55,-118,ang),rot(-55,-118,ang)]; d.polygon(poly,fill=255)
def cuts(d,s):  # wrench jaw opening
    import math as m_
    ang=math.radians(40); c,sn=m_.cos(ang),m_.sin(ang)
    def rot(px,py): return (cx+px*c-py*sn)*s,(cy+px*sn+py*c)*s
    d.polygon([rot(-16,-210),rot(16,-210),rot(16,-150),rot(-16,-150)],fill=255)
    x,y=rot(0,125); r=11*s; d.ellipse([x-r,y-r,x+r,y+r],fill=255)
tm=np.clip(mask(tools,S)-mask(cuts,S),0,1)
er,ea=emblem(S,2.5,(cx-125,cy-125))
g,gc=glow(ea,26,0.6,[1.0,0.45,0.1])
wm,_=wordmark(S,(420,70),170)
# dark outline between tools and flame for separation
sep=np.clip(np.array(Image.fromarray((ea*255).astype(np.uint8)).filter(ImageFilter.MaxFilter(13))).astype(float)/255,0,1)
save2([(steel(tm,S),tm),(np.zeros((H,W,3)),sep*tm),(np.ones((H,W,3))*gc,g),(er,ea)]+wm,S,'logo_D')

# E: flame rising out of a hex nut
W,H=1500,380; S=(W,H); cx,cy=190,215
def hexnut(d,s):
    R=150; pts=[((cx+R*math.cos(math.radians(30+60*i)))*s,(cy+R*math.sin(math.radians(30+60*i)))*s) for i in range(6)]
    d.polygon(pts,fill=255)
def hole(d,s):
    r=92*s; d.ellipse([cx*s-r,cy*s-r,cx*s+r,cy*s+r],fill=255)
nm=np.clip(mask(hexnut,S)-mask(hole,S),0,1)
er,ea=emblem(S,2.3,(cx-117,cy-200))
g,gc=glow(ea,24,0.6,[1.0,0.45,0.1])
sep=np.clip(np.array(Image.fromarray((ea*255).astype(np.uint8)).filter(ImageFilter.MaxFilter(11))).astype(float)/255,0,1)
wm,_=wordmark(S,(420,70),170)
save2([(steel(nm,S),nm),(np.zeros((H,W,3)),sep*nm),(np.ones((H,W,3))*gc,g),(er,ea)]+wm,S,'logo_E')

# F: stacked: flame on a toolbox, wordmark under
W,H=1100,700; S=(W,H); cx=W/2
def box(d,s):
    d.rounded_rectangle([(cx-170)*s,300*s,(cx+170)*s,430*s],radius=14*s,fill=255)
    d.rounded_rectangle([(cx-70)*s,262*s,(cx+70)*s,300*s],radius=10*s,fill=255)
def boxcut(d,s):
    d.rounded_rectangle([(cx-48)*s,276*s,(cx+48)*s,300*s],radius=6*s,fill=255)
    d.rectangle([(cx-170)*s,345*s,(cx+170)*s,352*s],fill=255)
    d.rounded_rectangle([(cx-22)*s,335*s,(cx+22)*s,362*s],radius=4*s,fill=0)
bm=np.clip(mask(box,S)-mask(boxcut,S),0,1)
latch=mask(lambda d,s: d.rounded_rectangle([(cx-22)*s,335*s,(cx+22)*s,362*s],radius=4*s,fill=255),S)
bm=np.clip(bm+latch*0.0,0,1)
er,ea=emblem(S,2.6,(cx-130,20))
g,gc=glow(ea,26,0.6,[1.0,0.45,0.1])
tw=width('Flame',(cardo,150),0)+width('Kit',(cardo,150),0)+6
wm,_=wordmark(S,((W-tw)/2,450),150)
save2([(np.ones((H,W,3))*gc,g),(steel(bm,S),bm),(er,ea)]+wm,S,'logo_F')
