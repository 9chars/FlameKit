# (2026-11-30) Encodes FlameKit's own textures as the game stores them (full mip chains, largest first, levels
# under 4x4 as one 4x4 block): albedo BC7 (sRGB, 1024: 1398128 B), normal BC5 (1398128 B), roughness / height / ao BC4
# (699064 B each), and writes fk_textures.bin for the DLL (its format: "version 3" below; this paragraph is the first one): "FKTX", u32 version, u32 count, then per region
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
            # (2026-12-05, 4096 px: all 1M blocks at once wanted 8 GB) in batches; the same bytes
            for i in range(0,len(B4),65536):
                e,_=b7.encode_blocks(B4[i:i+65536].astype(np.float64)); data+=np.frombuffer(e,np.uint8).tobytes()
        elif kind=='bc5':
            data+=np.concatenate([bc4(B[:,:,0]),bc4(B[:,:,1])],1).tobytes()
        else:
            data+=bc4(B[:,:,0]).tobytes()
    return data
def bc1(B):  # N x 16 x 3 uint8 -> N x 8 bytes (4-colour mode: c0 > c1)
    B=B.astype(np.float64); lo=B.min(1); hi=B.max(1)
    def q565(c): return ((np.round(c[:,0]*31/255).astype(int)<<11)|(np.round(c[:,1]*63/255).astype(int)<<5)|np.round(c[:,2]*31/255).astype(int))
    def e565(v): return np.stack([((v>>11)&31)*255/31,((v>>5)&63)*255/63,(v&31)*255/31],1)
    c0=q565(hi); c1=q565(lo)
    same=c0==c1; c0=np.where(same&(c0<0xffff),c0+1,c0); c1=np.where(same&(c0>=0xffff),c1-1,c1)
    sw=c0<c1; c0,c1=np.where(sw,c1,c0),np.where(sw,c0,c1)
    p0=e565(c0); p1=e565(c1)
    pal=np.stack([p0,p1,(2*p0+p1)/3,(p0+2*p1)/3],1)
    idx=((B[:,:,None,:]-pal[:,None,:,:])**2).sum(3).argmin(2).astype(np.uint32)
    bits=np.zeros(len(B),np.uint32)
    for k in range(16): bits|=idx[:,k]<<np.uint32(2*k)
    out=np.zeros((len(B),8),np.uint8)
    out[:,0]=c0&255; out[:,1]=c0>>8; out[:,2]=c1&255; out[:,3]=c1>>8
    for k in range(4): out[:,4+k]=(bits>>np.uint32(8*k))&255
    return out
_chain_old=chain
def chain(img, levels, kind):
    if kind!='bc1': return _chain_old(img, levels, kind)
    data=b''
    for l in mips(img, levels):
        B=blk(pad4(l))[:,:,:3]
        for i in range(0,len(B),65536): data+=bc1(B[i:i+65536]).tobytes()  # (4096 px: in batches; the same bytes)
    return data
import hashlib, os
def load(prefix, name):
    im=Image.open(f'{prefix}_{name}.png')
    return np.array(im.convert('RGB')) if name in ('albedo','normal','emissive') else np.array(im.convert('L'))[...,None]
KIND={'albedo':'bc7','normal':'bc5','roughness':'bc4','height':'bc4','ao':'bc4','emissive':'bc1','metallic':'bc4','reflectance':'bc4'}
TAIL={'bc7':1392,'bc5':1392,'bc4':2744,'bc1':2744}
blob=b''; regions=[]; contents=[]; materials=[]
def put(data):
    global blob
    at=len(blob); blob+=data; return at
# new textures (own content entries in the game's content index, at places past the end of enshrouded_000.dat that
#    FlameKit serves): (material, template material, file prefix for all six sets, or per set {set: prefix})
VBASE=0xC0000000; vnext=VBASE
# (owner 17:49 "I DO NOT WANT YOU TO BORROW ANY EXISTING TEXTURE SLOTS": every texture of FlameKit's is a new entry)
# (18:47 owner "move them to the end": 255 down; 252 is the Ice Block; 2026-12-05: 250 the Diamond Block; 17:01 owner "a
# bright glow": drawn like 175, with its glow map; 2026-12-05 the Marijuana Wallpaper 249, drawn like the Deepforest
# Hardwood 176: its walls, floor, ceiling and edge band each their own)
NEW=[(254,134,'amethyst'),(253,175,'amethyst_obsidian'),(251,134,'jade_marble'),(250,175,'diamond'),
     (249,176,{'side':'mjw_wall','top':'mjw_floor','bottom':'mjw_ceiling','edge':'mjw_wall','edgeTop':'mjw_wall','noise':'mjw_wall'}),
     # (2026-12-10 owner 09:17 / 09:28) the Victorian Gold Wallpaper: as the Cannabis Wallpaper (its trim grown, kOwnDeco)
     (248,176,{'side':'vgw_wall','top':'vgw_floor','bottom':'vgw_ceiling','edge':'vgw_wall','edgeTop':'vgw_wall','noise':'vgw_wall'}),
     # (2026-12-10 owner 10:49 / 10:58) the Blue Art Deco Wallpaper: as the other wallpapers (its Palmwood trim grown)
     (247,176,{'side':'adw_wall','top':'adw_floor','bottom':'adw_ceiling','edge':'adw_wall','edgeTop':'adw_wall','noise':'adw_wall'})]  # (19:09 owner: no wood fade over the leaves: the edge band the wallpaper itself, as the game's wallpaper; the wood trim is grown, kOwnDeco)
# (2026-12-10 owner 11:50 / 12:01) the Ministry Magic Block: glazed green subway tiles on the walls, the edge band and the
# ceiling (owner: "The ceiling texture can remain the subway tile style"), the dark green checker its floor; no trim
NEW.append((246,176,{'side':'mmb_wall','top':'mmb_floor','bottom':'mmb_wall','edge':'mmb_wall','edgeTop':'mmb_wall','noise':'mmb_wall'}))
# (2026-12-11 owner 18:59 / 19:15) the Arcane Speaker Block: weathered walnut speaker panels on the walls, the edge band
# and the variation; weathered walnut planks on the floors and ceilings
NEW.append((245,176,{'side':'asb_wall','top':'asb_floor','bottom':'asb_floor','edge':'asb_wall','edgeTop':'asb_wall','noise':'asb_wall'}))
# the order of the materials section (custom_blocks.cpp OwnMaterial: per set, per map; metallic and reflectance since
# 2026-12-05, owner 17:18 "a high glossy glass like finish"; each optional, none keeps the template's)
SETS=['side','top','bottom','edge','edgeTop','noise']
FIELDS=['emissive','albedo','roughness','normal','height','ao','metallic','reflectance']
done={}  # (prefix, field) -> its (chain, tail) content indices: a map drawn in several sets is stored once
listing=[]  # per region pair its prefix and field (check.py reads it: fk_textures_list.txt)
for mat,tmpl,spec in NEW:
    idx=[]
    for st in SETS:
        prefix=spec if isinstance(spec,str) else spec[st]
        for f in FIELDS:
            if (prefix,f) in done: idx+=done[(prefix,f)]; continue
            if not os.path.exists(f'{prefix}_{f}.png'): idx+=[0xffffffff,0xffffffff]; continue  # none (the template's own)
            img=load(prefix,f); lv=int(np.log2(img.shape[0]))+1   # (19:20) any power-of-two size: 1024, 2048, 4096
            data=chain(img,lv,KIND[f]); at=put(data); tl=TAIL[KIND[f]]
            pair=[]
            for part,(size,dat_at) in (('chain',(len(data),at)),('tail',(tl,at+len(data)-tl))):
                h=hashlib.sha1(f'FlameKit {prefix} {f} {part}'.encode()).digest()[:12]
                key=struct.pack('<I',size)+h
                regions.append((0,vnext,size,dat_at)); contents.append((key,0,vnext)); pair.append(len(contents)-1)
                vnext=(vnext+size+0xfff)&~0xfff
            done[(prefix,f)]=pair; idx+=pair; listing.append(f'{prefix} {f}')
    materials.append((mat,tmpl,idx))
# (2026-12-10, owner 11:12 "the graphic are all scrambled on the thumb nail tiles") the textures' places must stay below
# FlameKit's icon places (custom_blocks.cpp kVirtualIcons: VBASE + 512 MB; were + 256 MB, which 0.15.650 overran)
ICON_PLACES=VBASE+0x20000000
assert vnext<=ICON_PLACES, 'the textures reach the icon places: 0x%x > 0x%x' % (vnext, ICON_PLACES)
open('fk_textures_list.txt','w').write('\n'.join(listing)+'\n')
# no new key may be one the game has
sys.path.insert(0,'/tmp/kfc')
try:
    from kfc import D,con_keys,con_n
    have=set(D[con_keys+i*16:con_keys+i*16+16] for i in range(con_n))
    assert not any(k in have for k,_,_ in contents)
except ImportError: pass
Z=ctypes.CDLL('libzstd.so.1'); Z.ZSTD_compressBound.restype=ctypes.c_size_t; Z.ZSTD_compress.restype=ctypes.c_size_t
Z.ZSTD_compress.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int]
cap=Z.ZSTD_compressBound(ctypes.c_size_t(len(blob))); dst=ctypes.create_string_buffer(cap)
cn=Z.ZSTD_compress(dst,cap,blob,len(blob),19)
# version 4: "FKTX", 4, regions {dat, offset, size, place in the blob}, contents {key 16 B, dat, offset},
# materials {material, template material, 96 content indices: per set of SETS, per map of FIELDS, chain and tail},
# blob size, packed size, the zstd blob (version 2 had 12: no metallic, no reflectance; version 3 16: no sets)
out=b'FKTX'+struct.pack('<II',4,len(regions))
for r in regions: out+=struct.pack('<IIII',*r)
out+=struct.pack('<I',len(contents))
for k,d,o in contents: out+=k+struct.pack('<II',d,o)
out+=struct.pack('<I',len(materials))
for m,t,ix in materials: out+=struct.pack('<II',m,t)+struct.pack('<%dI'%(2*len(FIELDS)*len(SETS)),*ix)
out+=struct.pack('<II',len(blob),cn)+dst.raw[:cn]
# (2026-12-05) FlameKit Native reads at most these (custom_blocks.cpp kTexFileMax, kTexBlobMax): past them every FlameKit
# texture would be missing in game, so refuse here instead (each material adds ~19.6 MB to the blob)
# (2026-12-10 owner 10:58, the Blue Art Deco Wallpaper) raised with custom_blocks.cpp's kTexFileMax / kTexBlobMax (was
# 128 / 256 MB, full at 250 MB): the file in at most 13 parts of 15 MB, the blob in the player's game only
FILE_MAX, BLOB_MAX = 192 << 20, 384 << 20
assert len(out) <= FILE_MAX and len(blob) <= BLOB_MAX, 'fk_textures.bin too big for FlameKit Native: file %d (max %d), blob %d (max %d)' % (len(out), FILE_MAX, len(blob), BLOB_MAX)
open('fk_textures.bin','wb').write(out)
print('fk_textures.bin',len(out),'bytes: regions',len(regions),'new contents',len(contents),'materials',len(materials),'blob',len(blob))
