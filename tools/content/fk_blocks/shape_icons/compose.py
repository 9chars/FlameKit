import numpy as np, os
from PIL import Image, ImageFilter
em=Image.open('emblem_solid.png')
def unpremul(im):
    a=np.array(im).astype(float); al=a[...,3:4]/255
    a[...,:3]=np.where(al>0,a[...,:3]/np.maximum(al,1e-6),0); return Image.fromarray(a.clip(0,255).astype('uint8'),'RGBA')
names=['2x2_Ramp_22','2x2_Cube','2x2_Ramp_45','4x2_Cube','4x4_Ramp_22','4x4_Ramp_45','3x3_Disc','05m','Blob_Rock','1x1m_Cube']
os.makedirs('out',exist_ok=True)
bw=96; bh=round(em.size[1]*bw/em.size[0])
badge=em.resize((bw,bh),Image.LANCZOS)
sh=Image.new('RGBA',(bw+16,bh+16),(0,0,0,0)); sh.paste((0,0,0,150),(8,10),badge.split()[3]); sh=sh.filter(ImageFilter.GaussianBlur(3))
for n in names:
    im=unpremul(Image.open(n+'.png'))
    c=Image.new('RGBA',(256,256),(0,0,0,0)); c.alpha_composite(im)
    x=256-bw-4; y=256-bh-4
    c.alpha_composite(sh,(x-8,y-8)); c.alpha_composite(badge,(x,y))
    c.save('out/'+n+'_fk.png')
bg=(22,38,58,255)
P=Image.new('RGBA',(5*264+8, 2*264+8+2*80+16),bg)
for i,n in enumerate(names):
    im=Image.open('out/'+n+'_fk.png')
    P.alpha_composite(im,(8+(i%5)*264, 8+(i//5)*264))
    P.alpha_composite(im.resize((70,70),Image.LANCZOS),(8+(i%5)*264, 2*264+16+(i//5)*80))
P.save('preview_fk.png')
