# (2026-11-30) Encodes the Amethyst Block's textures as the game stores them (full mip chains, largest first, levels
# under 4x4 as one 4x4 block): albedo BC7 (sRGB, 1024: 1398128 B), normal BC5 (1398128 B), roughness / height / ao BC4
# (699064 B each), and writes fk_textures.bin for the DLL: "FKTX", u32 version 1, u32 count, then per region
# {u32 dat, u32 offset, u32 size, u32 data offset in the decompressed blob}, u32 decompressed size, u32 compressed size,
# then the zstd-compressed blob. The regions are the unused "white" material's texture data in the game's files (its
# albedo, and the normal, roughness, height and ao that only the unused colour materials use), full chains and their
# separate mip tails (which are the chains' last bytes: checked 2026-11-30 against the files).
import numpy as np, ctypes, struct, sys
from PIL import Image
sys.path.insert(0, '../fk_blocks/icons')
import bc7_encode as b7
def mips(a, levels, normal=False):
    out=[]; cur=a.astype(np.float64)
    for k in range(levels):
        lv=cur
        if normal:
            v=lv/127.5-1; v/=np.maximum(np.linalg.norm(v,axis=2,keepdims=True),1e-6); lv=(v+1)*127.5
        out.append(np.clip(np.round(lv),0,255).astype(np.uint8))
        h,w=cur.shape[:2]
        if k<levels-1 and h>=2: cur=cur.reshape(h//2,2,w//2,2,-1).mean((1,3))
    return out
def pad4(l):
    h,w=l.shape[:2]
    if h>=4: return l
    ys=np.arange(4)%h; xs=np.arange(4)%w
    return l[ys][:,xs]
def blk(l):  # HxWxC -> N x 16 x C
    h,w,c=l.shape
    return l.reshape(h//4,4,w//4,4,c).transpose(0,2,1,3,4).reshape(-1,16,c)
def bc4(v):  # N x 16 uint8 -> N x 8 bytes (8-value mode: a0 > a1)
    v=v.astype(np.int32); a0=v.max(1); a1=v.min(1)
    flat=a0==a1; a0=np.where(flat,np.minimum(a0+1,255),a0); a1=np.where(flat&(a0==255)&(a1==255),254,a1)
    a0,a1=np.maximum(a0,a1),np.minimum(a0,a1)
    pal=np.stack([a0,a1]+[((7-k)*a0+k*a1)//7 for k in range(1,7)],1)  # codes 0..7
    idx=np.abs(v[:,:,None]-pal[:,None,:]).argmin(2).astype(np.uint64)
    bits=np.zeros(len(v),np.uint64)
    for k in range(16): bits|=idx[:,k]<<np.uint64(3*k)
    out=np.zeros((len(v),8),np.uint8); out[:,0]=a0; out[:,1]=a1
    for k in range(6): out[:,2+k]=((bits>>np.uint64(8*k))&np.uint64(255)).astype(np.uint8)
    return out
def chain(img, levels, kind):
    data=b''
    for l in mips(img, levels, normal=(kind=='bc5')):
        B=blk(pad4(l))
        if kind=='bc7':
            B4=np.concatenate([B,np.full(B.shape[:2]+(1,),255,np.uint8)],2) if B.shape[2]==3 else B
            e,_=b7.encode_blocks(B4.astype(np.float64)); data+=np.frombuffer(e,np.uint8).tobytes()
        elif kind=='bc5':
            data+=np.concatenate([bc4(B[:,:,0]),bc4(B[:,:,1])],1).tobytes()
        else:
            data+=bc4(B[:,:,0]).tobytes()
    return data
L=11
alb=np.array(Image.open('amethyst_albedo.png').convert('RGB'))
nrm=np.array(Image.open('amethyst_normal.png').convert('RGB'))
one=lambda n: np.array(Image.open(f'amethyst_{n}.png').convert('L'))[...,None]
maps={'albedo':chain(alb,L,'bc7'),'normal':chain(nrm,L,'bc5'),'roughness':chain(one('roughness'),L,'bc4'),
      'height':chain(one('height'),L,'bc4'),'ao':chain(one('ao'),L,'bc4')}
for k,v in maps.items(): print(k,len(v))
assert len(maps['albedo'])==1398128 and len(maps['normal'])==1398128 and all(len(maps[k])==699064 for k in ('roughness','height','ao'))
# (dat, offset, size): full chain then its tail (the chain's last bytes)
R=[('albedo',43,0x16e5a000,1398128),('albedo',53,0x3a06c000,1392),
   ('normal',42,0x1cebe000,1398128),('normal',53,0x3aaf1000,1392),
   ('roughness',42,0x1ce13000,699064),('roughness',53,0x3a505000,2744),
   ('height',42,0x1d014000,699064),('height',53,0x3b9eb000,2744),
   ('ao',42,0x1d0bf000,699064),('ao',53,0x399bd000,2744)]
blob=b''; at={}
for k in maps: at[k]=len(blob); blob+=maps[k]
Z=ctypes.CDLL('libzstd.so.1'); Z.ZSTD_compressBound.restype=ctypes.c_size_t; Z.ZSTD_compress.restype=ctypes.c_size_t
Z.ZSTD_compress.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int]
cap=Z.ZSTD_compressBound(ctypes.c_size_t(len(blob))); dst=ctypes.create_string_buffer(cap)
cn=Z.ZSTD_compress(dst,cap,blob,len(blob),19)
hdr=b'FKTX'+struct.pack('<II',1,len(R))
for k,d,o,s in R: hdr+=struct.pack('<IIII',d,o,s,at[k]+len(maps[k])-s)
hdr+=struct.pack('<II',len(blob),cn)
open('fk_textures.bin','wb').write(hdr+dst.raw[:cn])
print('fk_textures.bin',len(hdr)+cn,'bytes (blob',len(blob),')')
