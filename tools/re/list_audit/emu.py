exec(open('/tmp/re/pe_load.py').read())
import pickle, struct, collections, sys
from unicorn import *
from unicorn.x86_const import *
info=pickle.load(open('/tmp/re/ginfo2.pkl','rb'))
FATAL=0x140030690; ALLOC_MUST=0x14088cd20; ALLOC_TRY=0x14088cf80; FREE=0x1408a2a80; MEMMOVE=0x1413f9d40
STR=va_of(d.find(b"No allocator set in BaseDynamicArray"))
def mk():
    mu=Uc(UC_ARCH_X86,UC_MODE_64)
    img=base; size=(max(s[1]+max(s[2],s[4]) for s in secs)+0xfff)&~0xfff
    mu.mem_map(img,size)
    mu.mem_write(img,d[:0x1000])
    for n,sva,vs,ra,rs in secs: mu.mem_write(img+sva,d[ra:ra+min(rs,vs if vs else rs)])
    mu.mem_map(0x10000000,0x200000)   # stack
    mu.mem_map(0x20000000,0x4000000)   # list + heap
    mu.mem_map(0x7ffe0000,0x1000)
    return mu
mu=mk()
# gs base for TEB-ish reads
SENT=0x30000000; mu.mem_map(SENT,0x1000); mu.mem_write(SENT,b'\xcc'*0x1000)
mu.mem_map(0x40000000,0x10000)
mu.reg_write(UC_X86_REG_GS_BASE,0x40000000)
snap=mu.context_save()
def run(f,setup,flag):
    L=0x20000000; HEAP=[0x21000000]; ev={'fatal':False,'allocs':[],'frees':[],'ret':None,'err':None,'other':collections.Counter()}
    mu.mem_write(0x20000000,b'\0'*0x100000)
    setup(L)
    rsp=0x10100000; mu.mem_write(rsp,struct.pack('<Q',SENT))
    for r in (UC_X86_REG_RAX,UC_X86_REG_RBX,UC_X86_REG_RSI,UC_X86_REG_RDI,UC_X86_REG_RBP,UC_X86_REG_R9,UC_X86_REG_R10,UC_X86_REG_R11,UC_X86_REG_R12,UC_X86_REG_R13,UC_X86_REG_R14,UC_X86_REG_R15): mu.reg_write(r,0)
    mu.reg_write(UC_X86_REG_RSP,rsp); mu.reg_write(UC_X86_REG_RCX,L); mu.reg_write(UC_X86_REG_RDX,REQ[0]); mu.reg_write(UC_X86_REG_R8,flag)
    def fake_ret(uc,val):
        sp=uc.reg_read(UC_X86_REG_RSP); ra=struct.unpack('<Q',uc.mem_read(sp,8))[0]
        uc.reg_write(UC_X86_REG_RSP,sp+8); uc.reg_write(UC_X86_REG_RIP,ra); uc.reg_write(UC_X86_REG_RAX,val)
    def hook(uc,addr,size,ud):
        if addr==SENT: ev['ret']=uc.reg_read(UC_X86_REG_RAX)&0xff; uc.emu_stop(); return
        if addr==FATAL:
            ev['fatal']=uc.reg_read(UC_X86_REG_RDX)==STR; ev['fatalstr']=uc.reg_read(UC_X86_REG_RDX); uc.emu_stop(); return
        if addr in (ALLOC_MUST,ALLOC_TRY):
            n=uc.reg_read(UC_X86_REG_RDX); p=HEAP[0]; HEAP[0]+= (n+0xfff)&~0xfff; ev['allocs'].append((addr==ALLOC_TRY,n)); fake_ret(uc,p); return
        if addr==FREE: ev['frees'].append(uc.reg_read(UC_X86_REG_RDX)); fake_ret(uc,0); return
        if addr==MEMMOVE:
            dst=uc.reg_read(UC_X86_REG_RCX); src=uc.reg_read(UC_X86_REG_RDX); n=uc.reg_read(UC_X86_REG_R8)
            if n<0x400000: uc.mem_write(dst,bytes(uc.mem_read(src,n)))
            fake_ret(uc,dst); return
    h=mu.hook_add(UC_HOOK_CODE,hook,begin=0x140030690,end=0x140030690)
    h2=mu.hook_add(UC_HOOK_CODE,hook,begin=0x14088cd20,end=0x14088cd20)
    h3=mu.hook_add(UC_HOOK_CODE,hook,begin=0x14088cf80,end=0x14088cf80)
    h4=mu.hook_add(UC_HOOK_CODE,hook,begin=FREE,end=FREE)
    h5=mu.hook_add(UC_HOOK_CODE,hook,begin=MEMMOVE,end=MEMMOVE)
    h6=mu.hook_add(UC_HOOK_CODE,hook,begin=SENT,end=SENT)
    try: mu.emu_start(f,0,count=20000)
    except UcError as e: ev['err']=str(e)+' at '+hex(mu.reg_read(UC_X86_REG_RIP))
    for x in (h,h2,h3,h4,h5,h6): mu.hook_del(x)
    return ev
REQ=[0]
