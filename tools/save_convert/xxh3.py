# XXH3-64 (seed 0, default secret), written from the public spec.
import struct
M=0xFFFFFFFFFFFFFFFF
P32_1,P32_2,P32_3=0x9E3779B1,0x85EBCA77,0xC2B2AE3D
P64_1,P64_2,P64_3,P64_4,P64_5=0x9E3779B185EBCA87,0xC2B2AE3D27D4EB4F,0x165667B19E3779F9,0x85EBCA77C2B2AE63,0x27D4EB2F165667C5
SECRET=bytes.fromhex(
'b8fe6c3923a44bbe7c01812cf721ad1cded46de9839097db7240a4a4b7b3671fcb79e64eccc0e578825ad07dccff7221b8084674f743248ee03590e6813a264c'
'3c2852bb91c300cb88d0658b1b532ea371644897a20df94e3819ef46a9deacd8a8fa763fe39c343ff9dcbbc7c70b4f1d8a51e04bcdb45931c89f7ec9d9787364'
'eac5ac8334d3ebc3c581a0fffa1363eb170ddd51b7f0da49d316552629d4689e2b16be587d47a1fc8ff8b8d17ad031ce45cb3a8f95160428afd7fbcabb4b407e')
def r64(b,o): return struct.unpack_from('<Q',b,o)[0]
def r32(b,o): return struct.unpack_from('<I',b,o)[0]
def mul128_fold64(a,b):
    p=a*b; return (p&M)^(p>>64)
def xxh64_avalanche(h):
    h^=h>>33; h=(h*P64_2)&M; h^=h>>29; h=(h*P64_3)&M; h^=h>>32; return h
def avalanche(h):
    h^=h>>37; h=(h*0x165667919E3779F9)&M; h^=h>>32; return h
def rrmxmx(h,ln):
    h^=((h<<49)|(h>>15))&M ^ ((h<<24)|(h>>40))&M
    h=(h*0x9FB21C651E98DF25)&M; h^=(h>>35)+ln; h=(h*0x9FB21C651E98DF25)&M; h^=h>>28; return h
def mix16(b,o,s,so,seed=0):
    lo=r64(b,o); hi=r64(b,o+8)
    return mul128_fold64(lo^((r64(s,so)+seed)&M), hi^((r64(s,so+8)-seed)&M))
def len1to3(b):
    n=len(b); c1=b[0]; c2=b[n>>1]; c3=b[n-1]
    comb=(c1<<16)|(c2<<24)|c3|(n<<8)
    bitflip=(r32(SECRET,0)^r32(SECRET,4))
    return xxh64_avalanche(comb^bitflip)
def len4to8(b):
    n=len(b); i1=r32(b,0); i2=r32(b,n-4)
    bitflip=(r64(SECRET,8)^r64(SECRET,16))
    inp=(i2+(i1<<32))&M
    return rrmxmx(inp^bitflip,n)
def len9to16(b):
    n=len(b)
    bl=(r64(SECRET,24)^r64(SECRET,32)); bh=(r64(SECRET,40)^r64(SECRET,48))
    lo=r64(b,0)^bl; hi=r64(b,n-8)^bh
    acc=(n+((lo>>56|(lo<<8&M))&M if False else 0))  # placeholder, replaced below
    sw=int.from_bytes(lo.to_bytes(8,'little'),'big')
    acc=(n+sw+hi+mul128_fold64(lo,hi))&M
    return avalanche(acc)
def len0to16(b):
    n=len(b)
    if n>8: return len9to16(b)
    if n>=4: return len4to8(b)
    if n: return len1to3(b)
    return xxh64_avalanche(r64(SECRET,56)^r64(SECRET,64))
def len17to128(b):
    n=len(b); acc=(n*P64_1)&M
    if n>32:
        if n>64:
            if n>96:
                acc=(acc+mix16(b,48,SECRET,96))&M; acc=(acc+mix16(b,n-64,SECRET,112))&M
            acc=(acc+mix16(b,32,SECRET,64))&M; acc=(acc+mix16(b,n-48,SECRET,80))&M
        acc=(acc+mix16(b,16,SECRET,32))&M; acc=(acc+mix16(b,n-32,SECRET,48))&M
    acc=(acc+mix16(b,0,SECRET,0))&M; acc=(acc+mix16(b,n-16,SECRET,16))&M
    return avalanche(acc)
def len129to240(b):
    n=len(b); acc=(n*P64_1)&M
    for i in range(8): acc=(acc+mix16(b,16*i,SECRET,16*i))&M
    acc=avalanche(acc)
    for i in range(8,n//16): acc=(acc+mix16(b,16*i,SECRET,16*(i-8)+3))&M
    acc=(acc+mix16(b,n-16,SECRET,136-17))&M
    return avalanche(acc)
STRIPE=64; SECRET_LEN=192; NB=(SECRET_LEN-STRIPE)//8  # 16 stripes per block
def accumulate_512(acc,b,o,so):
    for i in range(8):
        dv=r64(b,o+8*i); dk=dv^r64(SECRET,so+8*i)
        acc[i^1]=(acc[i^1]+dv)&M
        acc[i]=(acc[i]+(dk&0xFFFFFFFF)*(dk>>32))&M
def scramble(acc):
    for i in range(8):
        a=acc[i]; a^=a>>47; a^=r64(SECRET,SECRET_LEN-STRIPE+8*i); acc[i]=(a*P32_1)&M
def mix2(acc,i,so): return mul128_fold64(acc[i]^r64(SECRET,so),acc[i+1]^r64(SECRET,so+8))
def hash_long(b):
    n=len(b); acc=[P32_3,P64_1,P64_2,P64_3,P64_4,P32_2,P64_5,P32_1]
    block=STRIPE*NB; nblocks=(n-1)//block
    for k in range(nblocks):
        for s in range(NB): accumulate_512(acc,b,k*block+s*STRIPE,s*8)
        scramble(acc)
    nst=((n-1)-block*nblocks)//STRIPE
    for s in range(nst): accumulate_512(acc,b,nblocks*block+s*STRIPE,s*8)
    accumulate_512(acc,b,n-STRIPE,SECRET_LEN-STRIPE-7)
    res=(n*P64_1)&M
    for i in range(4): res=(res+mix2(acc,2*i,11+16*i))&M
    return avalanche(res)
def xxh3_64(b):
    n=len(b)
    if n<=16: return len0to16(b)
    if n<=128: return len17to128(b)
    if n<=240: return len129to240(b)
    return hash_long(b)
