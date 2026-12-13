# call/jmp rel32 references to a target va: python3 xrefs.py <va hex>...
import pefile, struct, sys
pe=pefile.PE('/mnt/user-data/uploads/Enshrouded/enshrouded.exe', fast_load=True)
d=pe.__data__; base=pe.OPTIONAL_HEADER.ImageBase
t=[s for s in pe.sections if s.Name.startswith(b'.text')][0]
code=d[t.PointerToRawData:t.PointerToRawData+t.SizeOfRawData]; cva=base+t.VirtualAddress
import numpy as np
arr=np.frombuffer(code,dtype=np.uint8)
for tv in sys.argv[1:]:
    tv=int(tv,16); out=[]
    for op in (0xe8,0xe9):
        idx=np.nonzero(arr[:-5]==op)[0]
        rel=np.frombuffer(code,dtype=np.uint8)  # placeholder
        r=(arr[idx+1].astype(np.int64)|(arr[idx+2].astype(np.int64)<<8)|(arr[idx+3].astype(np.int64)<<16)|(arr[idx+4].astype(np.int64)<<24))
        r=np.where(r>=2**31,r-2**32,r)
        dest=cva+idx+5+r
        for i in idx[dest==tv]: out.append(('call' if op==0xe8 else 'jmp', hex(cva+i)))
    print(hex(tv), len(out), out[:30])
