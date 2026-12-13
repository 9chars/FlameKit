# (2026-12-13, block-look research) disassemble the player game exe: python3 tools/re/disasm.py <va hex> <bytes> (exe staged at /mnt/user-data/uploads/Enshrouded/enshrouded.exe; needs capstone, pefile)
import pefile, capstone, sys
pe=pefile.PE('/mnt/user-data/uploads/Enshrouded/enshrouded.exe', fast_load=True)
d=pe.__data__; base=pe.OPTIONAL_HEADER.ImageBase
md=capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
def va2off(va):
    for s in pe.sections:
        a=base+s.VirtualAddress
        if a<=va<a+s.Misc_VirtualSize: return va-a+s.PointerToRawData
def dis(va, n):
    o=va2off(va)
    for i in md.disasm(d[o:o+n], va): print('%x: %s %s'%(i.address,i.mnemonic,i.op_str))
dis(int(sys.argv[1],16), int(sys.argv[2],0))
