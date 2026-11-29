exec(open('logo2.py').read().split('# D: flame in front')[0])
import random
def metal(m,size,top,bot,light=1.0):
    W,H=size
    ys,xs=np.nonzero(m>0.01); y0,y1=ys.min(),ys.max()
    t=np.clip((np.arange(H)[:,None]-y0)/max(1,y1-y0),0,1)*np.ones((1,W))
    base=(np.array(top)*(1-t[...,None])+np.array(bot)*t[...,None])*light
    d=ndimage.distance_transform_edt(m>0.5); rim=np.clip(1-d/5,0,1)[...,None]
    sh=ndimage.shift(m,(3,3),order=1); hl=np.clip(m-sh,0,1)[...,None]
    return np.clip(base+rim*0.10+hl*0.25,0,1)
STEEL=([0.86,0.88,0.92],[0.38,0.41,0.47]); BRONZE=([0.95,0.80,0.55],[0.50,0.32,0.16]); GUN=([0.55,0.57,0.62],[0.18,0.19,0.22])
def nut_emblem(S,cx,cy,R,hole_r,colors,rounded=False,threads=False,flame_scale=None):
    W,H=S
    def hexnut(d,s):
        if rounded:
            d.polygon([((cx+R*math.cos(math.radians(60*i)))*s,(cy+R*math.sin(math.radians(60*i)))*s) for i in range(6)],fill=255)
            return
            pts=[]
            for i in range(6):
                a0=math.radians(60*i); 
                for k in range(-6,7):
                    a=a0+math.radians(k*1.2); rr=R*(1-0.0)
                    pts.append(((cx+R*math.cos(a0)+ (R*0.10)*math.cos(a0+math.radians(k*15)) - R*0.10*math.cos(a0))*s,(cy+R*math.sin(a0)+(R*0.10)*math.sin(a0+math.radians(k*15))-R*0.10*math.sin(a0))*s))
            d.polygon(pts,fill=255)
        else:
            d.polygon([((cx+R*math.cos(math.radians(60*i)))*s,(cy+R*math.sin(math.radians(60*i)))*s) for i in range(6)],fill=255)
    hole=lambda d,s: d.ellipse([(cx-hole_r)*s,(cy-hole_r)*s,(cx+hole_r)*s,(cy+hole_r)*s],fill=255)
    hm=mask(hexnut,S)
    if rounded:
        hm=ndimage.gaussian_filter(hm,R*0.07); hm=np.clip((hm-0.5)*6+0.5,0,1)
    nm=np.clip(hm-mask(hole,S),0,1)
    parts=[(metal(nm,S,*colors),nm)]
    ring=lambda r: mask(lambda d,s: d.ellipse([(cx-r)*s,(cy-r)*s,(cx+r)*s,(cy+r)*s],fill=255),S)
    sh=np.clip(ring(hole_r)-ring(hole_r-8),0,1)
    parts.append((np.ones((H,W,3))*np.array([0.14,0.13,0.14]),sh*0.9))
    if threads:
        for r in range(int(hole_r)-14,int(hole_r*0.55),-12):
            t=np.clip(ring(r)-ring(r-2.2),0,1); parts.append((np.ones((H,W,3))*np.array([0.30,0.22,0.16]),t*0.35))
    fs=flame_scale or hole_r*2.05/100
    er,ea=emblem(S,fs,(cx-50*fs+4,cy+hole_r*0.68-98*fs))
    g,gc=glow(ea,24,0.65,[1.0,0.45,0.1])
    parts+=[(np.ones((H,W,3))*gc,g),(er,ea)]
    return parts
def wordmark2(S,pos,px,kit_colors):
    W,H=S
    f1=text_mask(S,'Flame',(cardo,px),pos)
    w1=width('Flame',(cardo,px),0)+px*0.04
    f2=text_mask(S,'Kit',(cardo,px),(pos[0]+w1,pos[1]))
    warm=(np.array([1.0,0.80,0.40])*(1-np.linspace(0,1,H)[:,None,None])+np.array([0.95,0.42,0.10])*np.linspace(0,1,H)[:,None,None])*np.ones((1,W,1))
    return [(warm,f1),(metal(f2,S,*kit_colors,1.05),f2)], w1+width('Kit',(cardo,px),0)
def embers(S,area,n,seed):
    W,H=S; random.seed(seed); m=np.zeros((H,W))
    img=Image.new('L',(W*SS,H*SS),0); d=ImageDraw.Draw(img)
    for _ in range(n):
        x=random.uniform(area[0],area[2]); y=random.uniform(area[1],area[3]); r=random.uniform(1.5,4.0)
        d.ellipse([(x-r)*SS,(y-r)*SS,(x+r)*SS,(y+r)*SS],fill=int(random.uniform(150,255)))
    m=np.array(img.resize(S,Image.LANCZOS)).astype(float)/255
    g=np.array(Image.fromarray((m*255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(4))).astype(float)/255
    return [(np.ones((H,W,3))*np.array([1.0,0.5,0.12]),np.clip(g*1.2,0,1)),(np.ones((H,W,3))*np.array([1.0,0.85,0.5]),m)]
import glob as _g
fira=[f for f in _g.glob(FONTS+'firasans/*.ttf') if f.endswith('FiraSans-Medium.ttf')][0]
out=[]
# V1 bronze
S=(1200,380); p=nut_emblem(S,190,205,158,104,BRONZE); wm,_=wordmark2(S,(420,70),170,BRONZE); save2(p+wm,S,'v1'); out.append('v1')
# V2 gunmetal with threads + embers
S=(1200,380); p=nut_emblem(S,190,205,158,104,GUN); wm,_=wordmark2(S,(420,75),170,STEEL); save2(p+wm,S,'v2'); out.append('v2')
# V3 stacked, steel, rounded nut
S=(900,640); p=nut_emblem(S,450,210,170,112,STEEL,rounded=True); tw=width('Flame',(cardo,150),0)+150*0.04+width('Kit',(cardo,150),0); wm,_=wordmark2(S,((900-tw)/2,410),150,STEEL); save2(p+wm,S,'v3'); out.append('v3')
# V4 steel nut, fire-coloured wordmark with steel Kit, thin tagline
S=(1200,400); p=nut_emblem(S,190,205,158,104,STEEL); wm,_=wordmark2(S,(420,60),170,STEEL)
tl=text_mask(S,'MOD TOOLKIT FOR ENSHROUDED',(fira,30),(430,272),tracking=6)
save2(p+wm+[(np.ones((S[1],S[0],3))*np.array([0.72,0.70,0.66]),tl)],S,'v4'); out.append('v4')
