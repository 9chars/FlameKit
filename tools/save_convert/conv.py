import struct,re
def records(d):
    pos=[m.start() for m in re.finditer(b'S2BH',d)]+[len(d)]
    return pos
def get_base(d,g):
    pos=records(d)
    for i,p in enumerate(pos[:-1]):
        if d[p+14:p+18].hex()==g: return d[p:pos[i+1]]
def parse_chunks(data, box):
    # chunks start after 13 + 255*16; ends 4 bytes before the end (tail length)
    start=13+255*16; end=len(data)-4
    mn=[box[k]>>5 for k in range(3)]; mx=[(box[3+k]-1)>>5 for k in range(3)]
    expect=[(x,y,z) for z in range(mn[2],mx[2]+1) for y in range(mn[1],mx[1]+1) for x in range(mn[0],mx[0]+1)]
    hs=[]; o=start; ei=0
    # walk: find each expected header in sequence
    while ei<len(expect):
        x,y,z=expect[ei]; pat=struct.pack('<4H',x*32,y*32,z*32,6)
        j=data.find(pat,o)
        if j<0: raise ValueError('chunk %s not found'%(expect[ei],))
        if ei==0 and j!=start: raise ValueError('first chunk not at start: %d vs %d'%(j,start))
        hs.append((j,expect[ei])); o=j+8; ei+=1
    out=[]
    for i,(j,key) in enumerate(hs):
        e=hs[i+1][0] if i+1<len(hs) else end
        out.append((key,data[j:e]))
    return out
def crop_record(r, shrink):
    box=list(struct.unpack_from('<6I',r,30))
    nd,codec=struct.unpack_from('<II',r,54)
    data=r[62:62+nd]; tail=r[62+nd:]
    assert struct.unpack_from('<I',data,len(data)-4)[0]==len(tail)
    nb=[box[0]+shrink,box[1]+shrink,box[2]+shrink,box[3]-shrink,box[4]-shrink,box[5]-shrink]
    ch=parse_chunks(data,box)
    mn=[nb[k]>>5 for k in range(3)]; mx=[(nb[3+k]-1)>>5 for k in range(3)]
    kept=[c for (k,c) in ch if all(mn[i]<=k[i]<=mx[i] for i in range(3))]
    # tail
    u16,dx,dy,dz,cnt=struct.unpack_from('<HIIII',t:=tail,0)
    assert dx==box[3]-box[0] and dz==box[5]-box[2]
    ndx,ndy,ndz=dx-2*shrink,dy-2*shrink,dz-2*shrink
    W=dx//8; mask=tail[18:18+dx*dz//8] if False else tail[18:18+dx*dx//8]
    rowbytes=dx//8; nrows=len(mask)//rowbytes
    assert shrink%8==0
    sb=shrink//8
    ents=tail[18+len(mask):18+len(mask)+cnt*4]; rest=tail[18+len(mask)+cnt*4:]
    newmask=bytearray(); newents=bytearray(); ei=0
    for row in range(nrows):
        rb=mask[row*rowbytes:(row+1)*rowbytes]
        for bi,byte in enumerate(rb):
            n=bin(byte).count('1')
            keep = shrink<=row<nrows-shrink and sb<=bi<rowbytes-sb
            if keep:
                newmask.append(byte); newents+=ents[ei*4:(ei+n)*4]
            ei+=n
    assert ei==cnt
    ncnt=len(newents)//4
    ntail=struct.pack('<HIIII',u16,ndx,ndy,ndz,ncnt)+bytes(newmask)+bytes(newents)+rest
    ndata=data[:13+255*16]+b''.join(kept)+struct.pack('<I',len(ntail))
    hdr=bytearray(r[:62]); struct.pack_into('<6I',hdr,30,*nb); struct.pack_into('<I',hdr,54,len(ndata))
    return bytes(hdr)+ndata+ntail

def split_cells(payload):
    cells=[]; o=0
    while len(cells)<64:
        t=payload[o]
        if t>=0xC0:
            L=((t&0x3f)<<8)|payload[o+1]; cells.append(payload[o:o+2+L]); o+=2+L
        else:
            cells.append(payload[o:o+1]); o+=1
    return cells, payload[o:]
def crop_chunk(chunk, nb):
    x0,y0,z0,k=struct.unpack_from('<4H',chunk,0)
    cells,extra=split_cells(chunk[8:])
    out=[]
    for i,c in enumerate(cells):
        cx,cy,cz=i%4,(i//4)%4,i//16
        lo=(x0+cx*8,y0+cy*8,z0+cz*8)
        inside=all(lo[a]<=nb[3+a] and lo[a]+8>=nb[a] for a in range(3))
        out.append(c if inside else b'\x00')
    return chunk[:8]+b''.join(out)+extra

def chunk_len(data,o):
    p=o+8
    for n in range(64):
        t=data[p]; p+= 2+(((t&0x3f)<<8)|data[p+1]) if t>=0xC0 else 1
    return p-o
def parse_seq(data):
    start=13+255*16; end=len(data)-4; o=start; out=[]
    while o<end:
        L=chunk_len(data,o); x,y,z,k=struct.unpack_from('<4H',data,o)
        out.append(((x>>5,y>>5,z>>5),data[o:o+L])); o+=L
    assert o==end, (o,end)
    return out
def crop_tail(tail, box, nb):
    u16,dx,dy,dz,cnt=struct.unpack_from('<HIIII',tail,0)
    nx,nz=nb[3]-nb[0], nb[5]-nb[2]
    sx=nb[0]-box[0]; sz=nb[2]-box[2]
    nbytes=(dx*dz+7)//8; mask=tail[18:18+nbytes]
    ents=tail[18+nbytes:18+nbytes+cnt*4]; rest=tail[18+nbytes+cnt*4:]
    def bit(i): return (mask[i>>3]>>(i&7))&1
    newbits=[]; newents=bytearray(); ei=0
    for zz in range(dz):
        for xx in range(dx):
            i=zz*dx+xx
            if bit(i):
                if sx<=xx<sx+nx and sz<=zz<sz+nz: newents+=ents[ei*4:ei*4+4]; newbits.append(1)
                else: pass
                ei+=1
            elif sx<=xx<sx+nx and sz<=zz<sz+nz: newbits.append(0)
            if bit(i) and not (sx<=xx<sx+nx and sz<=zz<sz+nz): pass
    # rebuild newbits in order (z outer, x inner) for kept region
    nm=bytearray((nx*nz+7)//8); k=0; ei2=0
    flat=[]
    for zz in range(sz,sz+nz):
        for xx in range(sx,sx+nx):
            flat.append(bit(zz*dx+xx))
    for i,b in enumerate(flat):
        if b: nm[i>>3]|=1<<(i&7)
    assert ei==cnt
    ncnt=sum(flat)
    return struct.pack('<HIIII',u16,nx,dy-(dy-(nb[4]-nb[1])),nz,ncnt)+bytes(nm)+bytes(newents)+rest
def convert_record(r, shrink):
    box=list(struct.unpack_from('<6I',r,30)); nd=struct.unpack_from('<I',r,54)[0]
    data=r[62:62+nd]; tail=r[62+nd:]
    nb=[box[0]+shrink,box[1]+shrink,box[2]+shrink,box[3]-shrink,box[4]-shrink,box[5]-shrink]
    mn=[nb[k]>>5 for k in range(3)]; mx=[nb[3+k]>>5 for k in range(3)]
    kept=[crop_chunk(c,nb) for (k,c) in parse_seq(data) if all(mn[i]<=k[i]<=mx[i] for i in range(3))]
    ntail=crop_tail(tail,box,nb)
    ndata=data[:13+255*16]+b''.join(kept)+struct.pack('<I',len(ntail))
    hdr=bytearray(r[:62]); struct.pack_into('<6I',hdr,30,*nb); struct.pack_into('<I',hdr,54,len(ndata))
    return bytes(hdr)+ndata+ntail
