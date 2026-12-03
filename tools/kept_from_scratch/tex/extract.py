import sys,os
game=sys.argv[1]; out=open(sys.argv[3],'wb')
for line in open(sys.argv[2]):
    c,o,n=map(int,line.split())
    with open(os.path.join(game,'enshrouded_%03d.dat'%c),'rb') as f:
        f.seek(o); b=f.read(n)
    out.write(b.ljust(n,b'\0'))
out.close(); print('ok')
