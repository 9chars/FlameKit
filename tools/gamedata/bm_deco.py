# (2026-12-05, the Marijuana Wallpaper) the edge objects inspector; usage at the top. ctypes.json: exe_types.py of the game exe
# Dumps BuildingMaterialParametersResource: per building material its mapping, edgeOnlySide and deco object rules, and
# the deco object models (their export node names). Read only. usage: deco.py <game> <kfc.py> <ctypes.json>
import sys, struct, json, uuid
game, kfcpy, cj = sys.argv[1], sys.argv[2], sys.argv[3]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
T = json.load(open(cj))['types']; byn = {x['qualifiedName']: x for x in T}
def enum(name):
    return {v: k for k, v in byn[name].get('enumValues', {}).items()} if 'enumValues' in byn[name] else {}
RULE = enum('keen::DecoObjectRuleType'); PART = enum('keen::DecoObjectPartMode'); MAP = enum('keen::BuildingMappingType')
th = byn['keen::BuildingMaterialParametersResource']['qualifiedHash']; mh = byn['keen::Model']['qualifiedHash']
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
def arr(b, f):  # BlobArray: {i32 rel offset, u32 count}
    o = struct.unpack_from("<i", b, f)[0]; return (f + o if o else -1), u32(b, f + 4)
res = [i for i in range(n) if key(i)[1] == th]
print("resources of the type:", [(uuid.UUID(bytes_le=key(i)[0]), key(i)[2]) for i in res])
r = resource_at(res[0])
mp, mn = arr(r, 0); dp_, dn_ = arr(r, 8)
names = []
for j in range(dn_):
    g = r[dp_ + j * 16: dp_ + j * 16 + 16]
    nm = "?"
    for i in range(n):
        if key(i)[0] == g and key(i)[1] == mh:
            m = resource_at(i); so, sl = arr(m, 0x10); nm = m[so:so + sl].split(b"\0")[0].decode("latin1") if so >= 0 else "?"; break
    names.append(nm)
print("models", dn_)
for j, nm in enumerate(names): print("  model %d %s" % (j, nm))
print("materials", mn)
for k in range(mn):
    e = mp + k * 12
    mapping, eos = r[e], r[e + 1]
    rp, rn = arr(r, e + 4)
    if not rn and not eos and not mapping: continue
    print("material %d mapping %s edgeOnlySide %d rules %d" % (128 + k, MAP.get(mapping, mapping), eos, rn))
    for q in range(rn):
        s = rp + q * 80
        def ml(f):
            p, c = arr(r, s + f); return [u32(r, p + 4 * z) for z in range(c)] if p >= 0 else []
        dens = struct.unpack_from("<f", r, s + 8)[0]; off = struct.unpack_from("<3f", r, s + 0x10)
        print("   %-26s %-16s dens %.2f off %s start %s mid %s end %s%s%s" % (RULE.get(r[s], r[s]), PART.get(r[s + 1], r[s + 1]), dens,
              tuple(round(v, 3) for v in off), ml(0x34), ml(0x3c), ml(0x44), " sym" if r[s + 4] else "", " hideUnderRoof" if r[s + 0x31] else ""))
