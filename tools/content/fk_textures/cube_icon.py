# (2026-11-30 17:20, owner: "that top most corner is way too high... it needs to be isometric") A block icon: the
# texture on the three visible faces of a true isometric cube (faces at 120 degrees, vertical edges upright, the hexagon
# as tall as the canvas allows), shaded per face (top lightest, right darkest), light edges. Replaces the skewed cube of
# ice_icon.py. Usage: python3 cube_icon.py texture.png out.png
from PIL import Image, ImageDraw, ImageFilter
import numpy as np, numpy.linalg as la, sys
S=512; cx,cy=256,256; L=236; h=L*np.sqrt(3)/2   # edge length on screen; half the hexagon's width
T=(cx,cy-L); TL=(cx-h,cy-L/2); TR=(cx+h,cy-L/2); C=(cx,cy); BL=(cx-h,cy+L/2); BR=(cx+h,cy+L/2); B=(cx,cy+L)
faces={'top':([TL,T,TR,C],1.16),'left':([TL,C,B,BL],0.95),'right':([C,TR,BR,B],0.74)}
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
