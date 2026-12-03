import sys, struct, uuid
exec(open(sys.argv[0].replace("tree.py","kfc_copy.py")).read())
r = resource_at(4024)
open("tree.bin","wb").write(r)
no, nn = struct.unpack_from("<II", r, 0); lo, ln = struct.unpack_from("<II", r, 8)
print(len(r), no, nn, lo, ln)
for base in (no, 0+no):
    pass
nodes=[]
for k in range(nn):
    o = no + k*140
    nid, = struct.unpack_from("<I", r, o)
    name, desc, ple = struct.unpack_from("<III", r, o+12)
    au = r[o+24:o+40]; aid, = struct.unpack_from("<I", r, o+40)
    imp = r[o+76:o+92]
    cost, typ, cls, mx, li = struct.unpack_from("<HBBBB", r, o+132)
    nodes.append((nid,name,desc,typ,cls,mx,uuid.UUID(bytes_le=imp[:16]), uuid.UUID(bytes_le=au)))
for x in nodes[:8]: print([hex(x[0]),hex(x[1]),hex(x[2]),x[3],x[4],x[5],str(x[6]),str(x[7])])
import json; json.dump([[hex(a) if isinstance(a,int) else str(a) for a in x] for x in nodes], open("nodes.json","w"))
print("nodes", len(nodes), "types", sorted(set(x[3] for x in nodes)))
