# The Red block icon's rim (owner 09:10 and 10:16: a black and white stroke around it): the glass cube it was made from
# has white highlights and a dark line all round its edge, outside the faces the pattern was laid on. Those pixels take
# the colour of the red just inside them, keeping their own light and shade but only within 0.65..1.25 of it, so the
# bumps still show and nothing is white or black. The alpha (the outline) stays.
import sys, numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage
src,dst=sys.argv[1],sys.argv[2]
a=np.array(Image.open(src).convert('RGBA')).astype(float)
S=a.shape[0]
faces={'top':[(215,35),(482,72),(352,112),(38,88)],'left':[(38,88),(352,112),(340,475),(60,385)],'right':[(352,112),(482,72),(462,340),(340,475)]}
m=Image.new('L',(S,S),0); d=ImageDraw.Draw(m)
for q in faces.values(): d.polygon(q,fill=255)
inside=np.array(m)>0
inside=ndimage.binary_erosion(inside,iterations=3)
seen=a[...,3]>0
edge=ndimage.distance_transform_edt(seen)<=5
rim=seen&(~inside|edge)
core=seen&~rim
rgb=a[...,:3]
lum=lambda c:(c[...,0]*0.3+c[...,1]*0.59+c[...,2]*0.11)
num=np.stack([ndimage.gaussian_filter(rgb[...,c]*core,8) for c in range(3)],-1); den=ndimage.gaussian_filter(core.astype(float),8)
for sig in (16,32,64):
    miss=den<0.05
    if not miss.any(): break
    num2=np.stack([ndimage.gaussian_filter(rgb[...,c]*core,sig) for c in range(3)],-1); den2=ndimage.gaussian_filter(core.astype(float),sig)
    num[miss]=num2[miss]; den[miss]=den2[miss]
C=num/np.maximum(den,1e-6)[...,None]
k=np.clip(lum(rgb)/np.maximum(lum(C),1),0.65,1.25)
new=np.clip(C*k[...,None],0,255)
# blend in over 2 px so there is no seam where the rim starts
w=np.clip(ndimage.distance_transform_edt(~rim)/2.0,0,1)  # 0 in the rim, 1 two px inside
w=np.where(rim,0,w)
out=a.copy(); out[...,:3]=new*(1-w[...,None])+rgb*w[...,None]
out[~seen,:3]=a[~seen,:3]
Image.fromarray(np.clip(out,0,255).astype(np.uint8),'RGBA').save(dst)
