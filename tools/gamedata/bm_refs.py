# (2026-12-05, the Marijuana Wallpaper) resource inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Lists the resources (by type) whose data holds a given GUID (bytes_le). Read only.
import sys, uuid, collections
game, kfcpy = sys.argv[1], sys.argv[2]; gs = [uuid.UUID(a).bytes_le for a in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
idx = sorted(range(n), key=lambda i: struct.unpack_from("<II", d, res_vals + i * 8)[0])  # in file order (chunk cache)
hits = collections.defaultdict(list)
for i in idx:
    g, t, part = key(i)
    try: r = resource_at(i)
    except Exception: continue
    for k, gg in enumerate(gs):
        if gg in r: hits[(k, t)].append((uuid.UUID(bytes_le=g), part, len(r)))
for (k, t), v in sorted(hits.items()):
    print("guid", k, "type %08x" % t, len(v), "resources:", ", ".join("%s/%d (%d B)" % x for x in v[:4]))
