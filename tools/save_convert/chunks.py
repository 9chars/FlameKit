import struct,re,sys
def bases(path):
    d=open(path,'rb').read()
    pos=[m.start() for m in re.finditer(b'S2BH',d)]
    out={}
    for p in pos:
        box=struct.unpack_from('<6I',d,p+30)
        if box[3]-box[0]>100000 or box[3]<=box[0]: continue
        n=struct.unpack_from('<I',d,p+54)[0]
        out[d[p+14:p+18].hex()]=(box,d[p+62:p+62+n])
    return out
def chunks(box,b):
    mn,mx=box[:3],box[3:]
    s=[]
    for o in range(0,len(b)-8):
        x,y,z,k=struct.unpack_from('<4H',b,o)
        if k==6 and all(v%32==0 for v in (x,y,z)) and all(mn[i]-64<=(x,y,z)[i]<=mx[i]+64 for i in range(3)):
            s.append((x//32,y//32,z//32))
    return s
