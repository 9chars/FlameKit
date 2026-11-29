import os,sys
os.chdir('/home/claude/flamekit/tools/content/loadscreen')
exec(open('logo4.py').read().split('out=[]')[0])
S=(900,640); cx,cy,R,hole_r=450,210,170,112
nut=nut_emblem(S,cx,cy,R,hole_r,STEEL,rounded=True)
print(len(nut))
parts=nut[:2]+[nut[-1]]
rgb,a=compose(S,parts)
ys,xs=np.nonzero(a>0.004); x0,x1,y0,y1=xs.min()-2,xs.max()+3,ys.min()-2,ys.max()+3
out=np.dstack([rgb,a])[y0:y1,x0:x1]
Image.fromarray((np.clip(out,0,1)*255+0.5).astype(np.uint8),'RGBA').save('/home/claude/shapeicons/emblem.png')
print(x1-x0,y1-y0)
