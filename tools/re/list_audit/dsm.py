import sys
exec(open('/tmp/re/pe_load.py').read())
from capstone import *
md=Cs(CS_ARCH_X86,CS_MODE_64); md.skipdata=True
a=int(sys.argv[1],16); n=int(sys.argv[2],0)
o=off(a)
for i in md.disasm(d[o:o+n],a):
    print(hex(i.address), i.mnemonic, i.op_str)
