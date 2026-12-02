import pefile, capstone, struct
pe=pefile.PE('/mnt/user-data/uploads/EnshroudedServer/enshrouded_server.exe', fast_load=True)
img=pe.get_memory_mapped_image(); base=pe.OPTIONAL_HEADER.ImageBase
md=capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
text=[s for s in pe.sections if s.Name.startswith(b'.text')][0]
def calls_to(target):
    out=[]
    lo=text.VirtualAddress; hi=lo+text.Misc_VirtualSize
    t=target-base
    i=lo
    b=img
    import re
    for m in re.finditer(b'\xe8', b[lo:hi]):
        p=lo+m.start()
        rel=struct.unpack_from('<i',b,p+1)[0]
        if p+5+rel==t: out.append(base+p)
    return out
def dis(addr, before=0x40, after=0x40):
    r=addr-base
    for i in md.disasm(img[r-before:r+after], addr-before):
        print(hex(i.address), i.mnemonic, i.op_str)
