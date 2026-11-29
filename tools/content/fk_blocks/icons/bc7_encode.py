# BC7 encoder (numpy): mode 6, and (2026-11-29, owner: an ugly black and white stroke around the Red block's icon)
# mode 5 for blocks with see-through pixels, when it fits them better: mode 5 keeps the alpha apart from the colour, so a
# see-through pixel stays see-through (mode 6 mixes both into one line, and at the icon's edge that gave pale and dark
# specks around it). Writes all mip levels back to back, levels under 4x4 as one 4x4 block (EML's layout).
import numpy as np, sys
from PIL import Image
W=np.array([0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64],dtype=np.int32)
def blocks(img):  # img HxWx4 uint8 (H,W multiples of 4) -> N x 16 x 4
    h,w,_=img.shape
    return img.reshape(h//4,4,w//4,4,4).transpose(0,2,1,3,4).reshape(-1,16,4).astype(np.float64)
def quant(e):  # N x 4 float endpoints -> best (c7 N x4, p N)
    best=None
    for p in (0,1):
        c=np.clip(np.round((e-p)/2.0),0,127)
        v=c*2+p; err=((v-e)**2).sum(1)
        if best is None: best=(c,np.full(len(e),p),err)
        else:
            m=err<best[2]; best=(np.where(m[:,None],c,best[0]),np.where(m,p,best[1]),np.where(m,err,best[2]))
    return best[0].astype(np.int32),best[1].astype(np.int32)
def palette(c0,p0,c1,p1):
    e0=(c0*2+p0[:,None]); e1=(c1*2+p1[:,None])  # N x 4
    return ((64-W)[None,:,None]*e0[:,None,:]+W[None,:,None]*e1[:,None,:]+32)>>6  # N x16 x4
def encode_blocks(B):
    n=len(B); mean=B.mean(1)
    X=B-mean[:,None,:]
    cov=np.einsum('nki,nkj->nij',X,X)
    v=np.ones((n,4))
    for _ in range(12):
        v=np.einsum('nij,nj->ni',cov,v); nv=np.linalg.norm(v,axis=1,keepdims=True); v=np.where(nv>1e-9,v/np.maximum(nv,1e-12),np.array([1,1,1,1])/2.0)
    t=np.einsum('nki,ni->nk',X,v)
    e0=mean+v*t.min(1)[:,None]; e1=mean+v*t.max(1)[:,None]
    best=None
    for it in range(3):
        c0,p0=quant(np.clip(e0,0,255)); c1,p1=quant(np.clip(e1,0,255))
        pal=palette(c0,p0,c1,p1)
        d=((B[:,:,None,:]-pal[:,None,:,:])**2).sum(3)  # N x16 x16
        idx=d.argmin(2); err=d.min(2).sum(1)
        if best is None or True:
            cand=(c0,p0,c1,p1,idx,err)
            if best is None: best=cand
            else:
                m=err<best[5]; best=tuple(np.where(m.reshape((-1,)+(1,)*(a.ndim-1)),a,b) for a,b in zip(cand,best))
        # least squares refine endpoints from indices
        wt=W[idx]/64.0  # N x16
        a=1-wt; b=wt
        aa=(a*a).sum(1); bb=(b*b).sum(1); ab=(a*b).sum(1)
        ax=np.einsum('nk,nkc->nc',a,B); bx=np.einsum('nk,nkc->nc',b,B)
        det=aa*bb-ab*ab; ok=np.abs(det)>1e-9
        ne0=np.where(ok[:,None],(bb[:,None]*ax-ab[:,None]*bx)/np.where(ok,det,1)[:,None],e0)
        ne1=np.where(ok[:,None],(aa[:,None]*bx-ab[:,None]*ax)/np.where(ok,det,1)[:,None],e1)
        e0,e1=ne0,ne1
    c0,p0,c1,p1,idx,err=best
    # anchor: index of pixel 0 must be < 8
    sw=idx[:,0]>=8
    c0,c1=np.where(sw[:,None],c1,c0),np.where(sw[:,None],c0,c1)
    p0,p1=np.where(sw,p1,p0),np.where(sw,p0,p1)
    idx=np.where(sw[:,None],15-idx,idx)
    out=np.zeros((n,16),np.uint8)
    for i in range(n):
        bits=1<<6; pos=7
        for ch in range(4):
            bits|=int(c0[i,ch])<<pos; pos+=7
            bits|=int(c1[i,ch])<<pos; pos+=7
        bits|=int(p0[i])<<pos; pos+=1
        bits|=int(p1[i])<<pos; pos+=1
        for k in range(16):
            nb=3 if k==0 else 4
            bits|=int(idx[i,k])<<pos; pos+=nb
        assert pos==128
        out[i]=np.frombuffer(bits.to_bytes(16,'little'),np.uint8)
    return out.tobytes(),err

W2=np.array([0,21,43,64],dtype=np.int32)
def encode_mode5(B):  # N x16 x4 -> (bytes N x16, decoded N x16 x4)
    n=len(B); rgb=B[:,:,:3]; al=B[:,:,3]
    w=np.clip(al/255.0,0.02,1.0)  # see-through pixels hardly count for the colour
    sw=w.sum(1,keepdims=True)
    mean=(rgb*w[...,None]).sum(1)/sw
    X=(rgb-mean[:,None,:])*np.sqrt(w)[...,None]
    cov=np.einsum('nki,nkj->nij',X,X)
    v=np.ones((n,3))
    for _ in range(12):
        v=np.einsum('nij,nj->ni',cov,v); nv=np.linalg.norm(v,axis=1,keepdims=True); v=np.where(nv>1e-9,v/np.maximum(nv,1e-12),np.ones(3)/np.sqrt(3))
    t=np.einsum('nki,ni->nk',rgb-mean[:,None,:],v)
    vis=al>=128
    tmin=np.where(vis.any(1),np.where(vis,t,np.inf).min(1),t.min(1)); tmax=np.where(vis.any(1),np.where(vis,t,-np.inf).max(1),t.max(1))
    e0=np.clip(mean+v*tmin[:,None],0,255); e1=np.clip(mean+v*tmax[:,None],0,255)
    def q7(e): return np.clip(np.round(e*127/255),0,127).astype(np.int32)
    def x7(c): return (c<<1)|(c>>6)
    for it in range(3):
        c0,c1=q7(e0),q7(e1)
        pal=((64-W2)[None,:,None]*x7(c0)[:,None,:]+W2[None,:,None]*x7(c1)[:,None,:]+32)>>6  # N x4 x3
        d=((rgb[:,:,None,:]-pal[:,None,:,:])**2).sum(3)
        ci=d.argmin(2)
        wt=W2[ci]/64.0; a_=(1-wt)*w; b_=wt*w
        aa=(a_*(1-wt)).sum(1); bb=(b_*wt).sum(1); ab=(a_*wt).sum(1)
        ax=np.einsum('nk,nkc->nc',a_,rgb); bx=np.einsum('nk,nkc->nc',b_,rgb)
        det=aa*bb-ab*ab; ok=np.abs(det)>1e-9
        e0=np.clip(np.where(ok[:,None],(bb[:,None]*ax-ab[:,None]*bx)/np.where(ok,det,1)[:,None],e0),0,255)
        e1=np.clip(np.where(ok[:,None],(aa[:,None]*bx-ab[:,None]*ax)/np.where(ok,det,1)[:,None],e1),0,255)
    c0,c1=q7(e0),q7(e1)
    pal=((64-W2)[None,:,None]*x7(c0)[:,None,:]+W2[None,:,None]*x7(c1)[:,None,:]+32)>>6
    ci=((rgb[:,:,None,:]-pal[:,None,:,:])**2).sum(3).argmin(2)
    a0=al.min(1).astype(np.int32); a1=al.max(1).astype(np.int32)
    apal=((64-W2)[None,:]*a0[:,None]+W2[None,:]*a1[:,None]+32)>>6
    ai=np.abs(al[:,:,None]-apal[:,None,:]).argmin(2)
    dec=np.concatenate([np.take_along_axis(pal,ci[...,None].repeat(3,2),1),np.take_along_axis(apal,ai,1)[...,None]],2)
    # anchors: the first pixel's index must have its top bit 0
    s1=ci[:,0]>=2; c0,c1=np.where(s1[:,None],c1,c0),np.where(s1[:,None],c0,c1); ci=np.where(s1[:,None],3-ci,ci)
    s2=ai[:,0]>=2; a0,a1=np.where(s2,a1,a0),np.where(s2,a0,a1); ai=np.where(s2[:,None],3-ai,ai)
    out=np.zeros((n,16),np.uint8)
    for i in range(n):
        bits=1<<5; pos=6+2  # mode 5, rotation 0
        for ch in range(3):
            bits|=int(c0[i,ch])<<pos; pos+=7
            bits|=int(c1[i,ch])<<pos; pos+=7
        bits|=int(a0[i])<<pos; pos+=8
        bits|=int(a1[i])<<pos; pos+=8
        for k in range(16):
            nb=1 if k==0 else 2
            bits|=int(ci[i,k])<<pos; pos+=nb
        for k in range(16):
            nb=1 if k==0 else 2
            bits|=int(ai[i,k])<<pos; pos+=nb
        assert pos==128
        out[i]=np.frombuffer(bits.to_bytes(16,'little'),np.uint8)
    return out,dec
def weighted_err(B,dec):  # colour error where it shows, and see-through mistakes counted hard
    w=B[:,:,3:4]/255.0
    return ((((dec[:,:,:3]-B[:,:,:3])**2)*w).sum((1,2)))+(((dec[:,:,3]-B[:,:,3])**2)*4).sum(1)
def palette6_dec(data,B):
    return None
def mips(img, levels):
    out=[]; cur=img.astype(np.float64)
    for k in range(levels):
        h,w,_=cur.shape
        out.append(np.clip(np.round(cur),0,255).astype(np.uint8))
        if k<levels-1:
            nh,nw=max(1,h//2),max(1,w//2)
            if h>=2 and w>=2: cur=cur[:nh*2,:nw*2].reshape(nh,2,nw,2,4).mean((1,3))
    return out
def pad4(l):
    h,w,_=l.shape
    if h>=4 and w>=4: return l
    ys=np.arange(4)%h; xs=np.arange(4)%w
    return l[ys][:,xs]
if __name__=='__main__':
    src,dst,size=sys.argv[1],sys.argv[2],int(sys.argv[3])
    im=Image.open(src).convert('RGBA')
    if im.size!=(size,size): im=im.resize((size,size),Image.LANCZOS)
    a=np.array(im)
    # (2026-11-29) the game's own icons are premultiplied (colour times alpha, see-through pixels black: checked on the
    # Blue Luminescent Block's and Granite's icons) and it draws them that way: a straight-alpha icon gets a light
    # fringe where it is partly see-through (the Red block's "black and white stroke"). So ours are premultiplied too.
    af=a.astype(np.float64); af[...,:3]=af[...,:3]*af[...,3:4]/255.0; a=np.clip(np.round(af),0,255).astype(np.uint8)
    levels=int(np.log2(size))+1
    data=b''
    import ctypes, os
    dec7=None
    for lib in ('/tmp/kfc/libbcx.so',):
        if os.path.exists(lib): dec7=ctypes.CDLL(lib)
    used5=0; total=0
    for l in mips(a,levels):
        B=blocks(pad4(l))
        b6,_=encode_blocks(B)
        b6=np.frombuffer(b6,np.uint8).reshape(-1,16).copy()
        if (B[:,:,3]<255).any():
            b5,d5=encode_mode5(B)
            # mode 6's own result, decoded, to compare (one block at a time through the decoder)
            d6=np.zeros_like(B)
            buf=ctypes.create_string_buffer(64)
            for i in range(len(B)):
                if (B[i,:,3]<255).any():
                    dec7.dec7(bytes(b6[i]),buf,4); d6[i]=np.frombuffer(buf.raw,np.uint8).reshape(16,4)
            e6=weighted_err(B,d6); e5=weighted_err(B,d5)
            use=(B[:,:,3]<255).any(1)&(e5<e6)
            b6[use]=b5[use]; used5+=int(use.sum())
        total+=len(B)
        data+=b6.tobytes()
    print('mode 5 blocks:',used5,'of',total)
    open(dst,'wb').write(data); print(dst,len(data),levels)
