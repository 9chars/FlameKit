exec(open('logo4.py').read().split('out=[]')[0])
import struct, subprocess
S=(900,640); cx,cy,R,hole_r=450,210,170,112
W,H=S
nut=nut_emblem(S,cx,cy,R,hole_r,STEEL,rounded=True)
static_parts=nut[:2]
tw=width('Flame',(cardo,150),0)+150*0.04+width('Kit',(cardo,150),0)
wm,_=wordmark2(S,((900-tw)/2,410),150,STEEL)
rgb,a=compose(S,static_parts+wm)
fs=hole_r*2.05/100; ox,oy=cx-50*fs+4,cy+hole_r*0.68-98*fs
masks=[shape(p,S,fs,(ox,oy)) for p in (outer,mid,inner)]
union=np.maximum.reduce(masks)
glow_base=ndimage.gaussian_filter(union,24)
# crop: everything that shows
allv=np.maximum.reduce([a,union,glow_base*0.6])
ys,xs=np.nonzero(allv>0.004); x0,x1,y0,y1=xs.min()-4,xs.max()+5,ys.min()-4,ys.max()+5
x0=max(0,x0); y0=max(0,y0); x1=min(W,x1); y1=min(H,y1)
cw,ch=x1-x0,y1-y0
# flame region (with the glow)
ys,xs=np.nonzero(np.maximum(union,glow_base*0.6)>0.004)
fx0,fx1,fy0,fy1=max(x0,xs.min()-2),min(x1,xs.max()+3),max(y0,ys.min()-2),min(y1,ys.max()+3)
fw,fh=fx1-fx0,fy1-fy0
# static picture: premultiplied BGRA
pm=np.dstack([rgb[...,2]*a,rgb[...,1]*a,rgb[...,0]*a,a])[y0:y1,x0:x1]
static=(np.clip(pm,0,1)*255+0.5).astype(np.uint8).tobytes()
reg=lambda m:(np.clip(m[fy0:fy1,fx0:fx1],0,1)*255+0.5).astype(np.uint8).tobytes()
blob=static+b''.join(reg(m) for m in masks)+reg(glow_base)
open('ls_raw.bin','wb').write(blob)
import json
base_y=oy+98*fs
json.dump(dict(cw=int(cw),ch=int(ch),fx=int(fx0-x0),fy=int(fy0-y0),fw=int(fw),fh=int(fh),top=float(oy-y0),base=float(base_y-y0),raw=len(blob)),open('ls_meta.json','w'))
print(cw,ch,fw,fh,len(blob))
