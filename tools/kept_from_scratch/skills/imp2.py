import sys, struct, json, re, uuid, collections
exec(open(sys.argv[0].replace("imp2.py","kfc_copy.py")).read())
nodes = json.load(open("nodes.json"))
idx = collections.defaultdict(list)
for i in range(n):
    g,t,p = key(i); idx[g].append(i)
for x in nodes:
    for col in (6,7):
        if x[col].startswith("00000000"): continue
        g = uuid.UUID(x[col]).bytes_le
        for i in idx.get(g, [])[:3]:
            r = resource_at(i)
            if re.search(rb"(?i)jump|airborne|glid", r):
                print(x[0], "type", x[3], "col", col, [s.decode() for s in re.findall(rb"[A-Za-z_][A-Za-z0-9_]{3,}", r) if re.search(rb"(?i)jump|air|glid|attr", s)][:12])
print("checked")
