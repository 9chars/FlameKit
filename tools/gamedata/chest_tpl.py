# (2026-12-05) # The loot chest templates' parts that tell their kind at run time: every template named LootChest* in templates.csv,
# its animation graph (AnimationGraphResourceComponent2 0xe0c0261e), collider (0x0e420682), RandomLoot (0x7f2a8502),
# slot count (0xfbabbb95). Usage: python3 chest_tpl.py <game dir> <templates.csv>
import sys, uuid, struct, os, csv
G, CSV = sys.argv[1], sys.argv[2]
sys.argv = [sys.argv[0], G]
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kfc
TPL = 0x39768775
names = {}
for row in csv.reader(open(CSV)):
    if len(row) > 1 and ("LootChest" in row[0] or "Chest" in row[0]) and "Enemy_" not in row[0] and "Furniture" not in row[0] and "8kMap" not in row[0]:
        try: names[uuid.UUID(row[1]).bytes_le] = row[0]
        except Exception: pass
res_keys, n = kfc.place(10)
want = {0xe0c0261e: "graph", 0x0e420682: "collider", 0x7f2a8502: "randomloot", 0xfbabbb95: "slots"}
for i in range(n):
    gb, t, part = kfc.key(i)
    if t != TPL or part != 0 or gb not in names: continue
    r = kfc.resource_at(i)
    co, cn = struct.unpack_from("<II", r, 16)
    base = 16 + co
    out = {}
    for k in range(cn):
        h, a, b = struct.unpack_from("<III", r, base + k * 12)
        if h in want:
            at = base + k * 12 + 4 + a
            blob = r[at:at + b]
            if want[h] in ("graph", "collider"): out[want[h]] = str(uuid.UUID(bytes_le=blob[:16])) if len(blob) >= 16 else blob.hex()
            elif want[h] == "randomloot": out[want[h]] = str(uuid.UUID(bytes_le=blob[4:20])) if len(blob) >= 20 else blob.hex()
            else: out[want[h]] = blob.hex()
    print(names[gb], out.get("graph"), out.get("collider"), out.get("randomloot"), out.get("slots"), sep="\t")
