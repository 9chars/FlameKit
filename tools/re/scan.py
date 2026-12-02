import sys, re
data=open(sys.argv[1],'rb').read()
def compile_pat(p):
    rx=b''
    for t in p.split():
        rx += b'.' if t=='??' else re.escape(bytes([int(t,16)]))
    return re.compile(rx, re.S)
for line in open(sys.argv[2]):
    if '\t' not in line: continue
    name, pat = line.rstrip('\n').split('\t',1)
    try: rx=compile_pat(pat)
    except Exception as e: print(name,'BAD',e); continue
    hits=[m.start() for m in rx.finditer(data)][:5]
    print(f"{name:28s} {len(hits)} {[hex(h) for h in hits]}")
