# Decodes fk_textures.bin back (bcdec) and compares with the PNGs: a check of the encoders and the regions.
import struct, ctypes, numpy as np
from PIL import Image
d=open('fk_textures.bin','rb').read(); assert d[:4]==b'FKTX'; v,n=struct.unpack_from('<II',d,4)
R=[struct.unpack_from('<IIII',d,12+i*16) for i in range(n)]; full,cn=struct.unpack_from('<II',d,12+n*16)
Z=ctypes.CDLL('libzstd.so.1'); Z.ZSTD_decompress.restype=ctypes.c_size_t
out=ctypes.create_string_buffer(full); got=Z.ZSTD_decompress(out,full,d[12+n*16+8:],cn); assert got==full; blob=out.raw
L=ctypes.CDLL('/tmp/texcat/librectall.so')
def dec(kind,b,w):
    px={1:4,4:1,5:2,7:4}[kind]; o=ctypes.create_string_buffer(w*w*px); L.rect(kind,b,o,w,w)
    return np.frombuffer(o.raw,np.uint8).reshape(w,w,px)
for (dat,off,size,at),name,kind,ch in zip(R[::2],['albedo','normal','roughness','height','ao'],[7,5,4,4,4],[3,2,1,1,1]):
    img=dec(kind,blob[at:],1024)[...,:ch].astype(float)
    ref=np.array(Image.open(f'amethyst_{name}.png')).astype(float); ref=ref[...,:ch] if ref.ndim==3 else ref[...,None]
    mse=((img-ref)**2).mean(); print(name,'dat',dat,hex(off),size,'PSNR %.1f dB'%(10*np.log10(255**2/max(mse,1e-9))))
for i in range(0,n,2):  # the tail = the chain's last bytes
    assert blob[R[i][3]+R[i][2]-R[i+1][2]:R[i][3]+R[i][2]]==blob[R[i+1][3]:R[i+1][3]+R[i+1][2]]
print('tails ok')
