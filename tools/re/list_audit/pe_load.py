import struct
EXE="/mnt/user-data/uploads/Enshrouded/enshrouded.exe"
d=open(EXE,'rb').read()
pe=struct.unpack_from('<I',d,0x3c)[0]
nsec=struct.unpack_from('<H',d,pe+6)[0]; opt=pe+24; osz=struct.unpack_from('<H',d,pe+20)[0]
base=struct.unpack_from('<Q',d,opt+24)[0]
secs=[]
for i in range(nsec):
    o=opt+osz+i*40; name=d[o:o+8].rstrip(b'\0').decode(); vs,va,rs,ra=struct.unpack_from('<IIII',d,o+8); secs.append((name,va,vs,ra,rs))
def off(va):
    rva=va-base
    for n,sva,vs,ra,rs in secs:
        if sva<=rva<sva+max(vs,rs): return rva-sva+ra
def va_of(o):
    for n,sva,vs,ra,rs in secs:
        if ra<=o<ra+rs: return base+sva+o-ra
text=[s for s in secs if s[0]=='.text'][0]
def fstart(va):
    o=off(va)
    while o>0:
        if d[o-1]==0xCC and d[o-2]==0xCC: return va_of(o)
        o-=1
