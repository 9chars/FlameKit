# (2026-11-30) A block icon: the texture on the three visible faces of the game's block icon cube, shaded per face (top
# lightest, right darkest), light edges. Usage: python3 cube_icon.py texture.png out.png [front corner y, default 140]
from PIL import Image, ImageDraw, ImageFilter
import numpy as np, numpy.linalg as la, sys
S=512
# The face corners of the game's own block icons (the Red block's, make_icon.py / ice_icon.py), with the front top
# corner lowered (owner 17:27: "put it back the way it was and just lower the front facing corner down a bit so it
# looks like a SQUARE cube"): it was at y 112.
FRONT=(352,int(sys.argv[3]) if len(sys.argv)>3 else 140)
faces={'top':([(215,35),(482,72),FRONT,(38,88)],1.18),'left':([(38,88),FRONT,(340,475),(60,385)],0.98),
       'right':([FRONT,(482,72),(462,340),(340,475)],0.72)}
tex=np.asarray(Image.open(sys.argv[1]).convert('RGB').resize((S,S),Image.LANCZOS)).astype(float)
def coeffs(quad):
    A=[];Bv=[]
    for (x,y),(u,v) in zip(quad,[(0,0),(S,0),(S,S),(0,S)]):
        A+=[[x,y,1,0,0,0,-u*x,-u*y],[0,0,0,x,y,1,-v*x,-v*y]]; Bv+=[u,v]
    return tuple(la.solve(np.array(A,float),np.array(Bv,float)))
rgb=np.zeros((S,S,3)); alpha=np.zeros((S,S))
for q,k in faces.values():
    m=Image.new('L',(S,S),0); ImageDraw.Draw(m).polygon(q,fill=255); m=np.asarray(m).astype(float)/255
    t=np.asarray(Image.fromarray(tex.astype(np.uint8)).transform((S,S),Image.PERSPECTIVE,coeffs(q),Image.BICUBIC)).astype(float)*k
    rgb=rgb*(1-m[...,None])+t*m[...,None]; alpha=np.maximum(alpha,m)
edges=Image.new('L',(S,S),0); d=ImageDraw.Draw(edges)
for q,_ in faces.values(): d.line(q+[q[0]],fill=255,width=5)
e=np.asarray(edges.filter(ImageFilter.GaussianBlur(2.5))).astype(float)/255*alpha
rgb=rgb*(1-e[...,None]*0.5)+np.array([235,240,250])*e[...,None]*0.5
a=Image.fromarray((alpha*255).astype('uint8')).filter(ImageFilter.GaussianBlur(0.8))
out=Image.fromarray(rgb.clip(0,255).astype('uint8')).convert('RGBA'); out.putalpha(a); out.save(sys.argv[2])
