# Reads fk_textures.bin (version 3) back: decodes every texture chain's largest mip (bcdec) and compares it with the
# PNG it came from; checks each tail is its chain's last bytes and the new contents' keys and places.
import struct, ctypes, numpy as np
from PIL import Image
d=open('fk_textures.bin','rb').read(); assert d[:4]==b'FKTX'; v,nr=struct.unpack_from('<II',d,4); assert v==3
p=12; R=[struct.unpack_from('<IIII',d,p+i*16) for i in range(nr)]; p+=nr*16
nc,=struct.unpack_from('<I',d,p); p+=4; C=[(d[p+i*24:p+i*24+16],)+struct.unpack_from('<II',d,p+i*24+16) for i in range(nc)]; p+=nc*24
nm,=struct.unpack_from('<I',d,p); p+=4; M=[struct.unpack_from('<18I',d,p+i*72) for i in range(nm)]; p+=nm*72
full,cn=struct.unpack_from('<II',d,p); p+=8
Z=ctypes.CDLL('libzstd.so.1'); Z.ZSTD_decompress.restype=ctypes.c_size_t
out=ctypes.create_string_buffer(full); assert Z.ZSTD_decompress(out,full,d[p:],cn)==full; blob=out.raw
L=ctypes.CDLL('/tmp/texcat/librectall.so')
def dec(kind,b,w):
    px={1:4,4:1,5:2,7:4}[kind]; o=ctypes.create_string_buffer(w*w*px); L.rect(kind,b,o,w,w)
    return np.frombuffer(o.raw,np.uint8).reshape(w,w,px)
def psnr(a,b): mse=((a-b)**2).mean(); return 10*np.log10(255**2/max(mse,1e-9))
KIND={'albedo':(7,3),'normal':(5,2),'roughness':(4,1),'height':(4,1),'ao':(4,1),'emissive':(1,3),'reflectance':(4,1)}
names=[('amethyst',f) for f in ('albedo','roughness','normal','height','ao')]+[('amethyst_obsidian',f) for f in ('emissive','albedo','roughness','normal','height','ao')]+[('jade_marble',f) for f in ('albedo','roughness','normal','height','ao')]+[('diamond',f) for f in ('emissive','albedo','roughness','normal','height','ao','reflectance')]
for i,(pre,f) in enumerate(names):
    ch,tl=R[2*i],R[2*i+1]
    assert blob[ch[3]+ch[2]-tl[2]:ch[3]+ch[2]]==blob[tl[3]:tl[3]+tl[2]]
    k,c=KIND[f]; ref=np.array(Image.open(f'{pre}_{f}.png')); w=ref.shape[0]; img=dec(k,blob[ch[3]:],w)[...,:c].astype(float)
    ref=ref.astype(float); ref=ref[...,:c] if ref.ndim==3 else ref[...,None]
    print(f'{pre} {f}: dat {ch[0]} 0x{ch[1]:x} {ch[2]} B, tail {tl[2]} B, {psnr(img,ref):.1f} dB')
for m in M:
    print('material',m[0],'template',m[1],'contents',m[2:])
    for j in m[2:]:
        if j==0xffffffff: continue
        key,dat,off=C[j]; assert struct.unpack_from('<I',key)[0]==[r for r in R if r[0]==dat and r[1]==off][0][2]
print('contents',nc,'ok')
