# FlameKit: the game's skill tree (SkillTreeResource, type 0xe4b6994f) as a TSV: node id (the hash in
# UnlockedSkillNodes.knownSkillNodes), node type, class, max level, cost, the unlock item's name (active skills).
import sys, struct, json, re, uuid, collections
exec(open(sys.argv[0].replace("skills_list.py","kfc_copy.py")).read())
idx = collections.defaultdict(list)
tree = None
for i in range(n):
    g,t,p = key(i); idx[g].append(i)
    if t == 0xe4b6994f: tree = i
r = resource_at(tree)
no, nn = struct.unpack_from("<II", r, 0)
out = ["node\ttype\tclass\tmax_level\tcost\tname_loca\tunlock_item\timpact_program"]
for k in range(nn):
    o = no + k*140
    nid, = struct.unpack_from("<I", r, o); name, = struct.unpack_from("<I", r, o+12)
    au = r[o+24:o+40]; imp = r[o+76:o+92]
    cost, typ, cls, mx, li = struct.unpack_from("<HBBBB", r, o+132)
    item = ""
    if any(au):
        for i in idx.get(au, [])[:1]:
            m = re.search(rb"[A-Za-z][A-Za-z0-9_]{4,}", resource_at(i)); item = m.group().decode() if m else ""
    out.append(f"{nid:08x}\t{typ}\t{cls}\t{mx}\t{cost}\t{name:08x}\t{item}\t{uuid.UUID(bytes_le=imp) if any(imp) else ''}")
open(sys.argv[2], "w").write("\n".join(out) + "\n")
print(len(out)-1, "nodes")
