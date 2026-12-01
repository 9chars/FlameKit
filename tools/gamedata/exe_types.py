#!/usr/bin/env python3
"""FlameKit's own reader of the game's reflection data (2026-12-01, the game update to build 1313305; owner 08:33:
"slowly start moving away from EMF and just start finding all the memory offsets ourselves").

Reads the type descriptors straight from enshrouded.exe / enshrouded_server.exe (static data in .rdata/.data: no game
has to run) and writes them as JSON in the same form as the type data FlameKit's analysis scripts already use
(ctypes.json: {"version", "types": [{index, name, qualifiedName, qualifiedHash, size, primitiveType, structFields
{name: {type, dataOffset}}, ...}]}). Written from the documented descriptor layout (EMF's re_reflection.md, MIT);
no EMF code is used.

  python3 -I exe_types.py <exe> <out.json>

Layout (build 1273043 .. 1313305): the master list is the longest {Type** data, u64 count} in .rdata/.data whose
every entry is a descriptor and none twice. Descriptor: +0x00 name slice, +0x10 impact name slice, +0x20 qualified
name slice, +0x30 Namespace*, +0x38 inner Type*, +0x40 u32 size, +0x44 u16 alignment, +0x46 u16 element alignment,
+0x48 u32 count, +0x4C u32 kind (low byte) | flags << 8, +0x50 u32 hash (FNV-1a-32 of the qualified name), +0x54 u32
internal hash, +0x58 Field* (0x30 each: name slice, Type*, u32 offset), +0x60 EnumValue* (0x28: name slice, i64).
A slice is {char* data, u64 length}.
"""
import json, struct, sys

KINDS = {1: 'BOOL', 2: 'UINT8', 3: 'SINT8', 4: 'UINT16', 5: 'SINT16', 6: 'UINT32', 7: 'SINT32', 8: 'UINT64',
         9: 'SINT64', 10: 'FLOAT32', 11: 'FLOAT64', 12: 'ENUM', 13: 'BITMASK8', 14: 'BITMASK16', 15: 'BITMASK32',
         16: 'BITMASK64', 17: 'TYPEDEF', 18: 'STRUCT', 19: 'STATIC_ARRAY', 20: 'DS_ARRAY', 21: 'DS_STRING',
         22: 'DS_OPTIONAL', 23: 'DS_VARIANT', 24: 'BLOB_ARRAY', 25: 'BLOB_STRING', 26: 'BLOB_OPTIONAL',
         27: 'BLOB_VARIANT', 28: 'OBJECT_REFERENCE', 29: 'GUID'}


class Image:
    def __init__(self, path):
        self.d = d = open(path, 'rb').read()
        pe = struct.unpack_from('<I', d, 0x3c)[0]
        nsec = struct.unpack_from('<H', d, pe + 6)[0]
        opt = struct.unpack_from('<H', d, pe + 20)[0]
        self.base = struct.unpack_from('<Q', d, pe + 24 + 24)[0]
        self.stamp = struct.unpack_from('<I', d, pe + 8)[0]
        self.secs = []
        for i in range(nsec):
            o = pe + 24 + opt + 40 * i
            name = d[o:o + 8].rstrip(b'\0').decode('latin1')
            vs, va, rs, ro = struct.unpack_from('<IIII', d, o + 8)
            self.secs.append((name, self.base + va, vs, ro, rs))

    def off(self, va):
        for _, sva, vs, ro, rs in self.secs:
            if sva <= va < sva + min(vs, rs) and ro:
                return ro + (va - sva)
        return None

    def q(self, va):
        o = self.off(va)
        return None if o is None or o + 8 > len(self.d) else struct.unpack_from('<Q', self.d, o)[0]

    def u32(self, va):
        o = self.off(va)
        return None if o is None else struct.unpack_from('<I', self.d, o)[0]

    def u16(self, va):
        o = self.off(va)
        return None if o is None else struct.unpack_from('<H', self.d, o)[0]

    def text(self, va):  # a slice {data, length}
        p, n = self.q(va), self.q(va + 8)
        if p is None or n is None or n > 4096:
            return None
        if n == 0:
            return ''
        o = self.off(p)
        if o is None or o + n >= len(self.d) or self.d[o + n] != 0:
            return None
        try:
            return self.d[o:o + n].decode('utf-8')
        except UnicodeDecodeError:
            return None


def looks_like_type(im, va):
    if va is None or va % 8 or im.off(va) is None or im.off(va + 0x97) is None:
        return False
    nm, qn = im.text(va), im.text(va + 0x20)
    if not nm or not qn:
        return False
    kind = im.u32(va + 0x4c) & 0xff
    al = im.u16(va + 0x44)
    return kind != 0 and al and (al & (al - 1)) == 0


def find_table(im):
    best = None
    for name, sva, vs, ro, rs in im.secs:
        if name not in ('.rdata', '.data'):
            continue
        n = min(vs, rs) // 8
        words = struct.unpack_from('<%dQ' % n, im.d, ro)
        lo, hi = im.base, im.base + 0x10000000
        for i in range(n - 1):
            p, c = words[i], words[i + 1]
            if not (lo <= p < hi) or not (1000 <= c <= 200000) or p % 8:
                continue
            if best and c <= best[1]:
                continue
            first, last = im.q(p), im.q(p + 8 * (c - 1))
            if not looks_like_type(im, first) or not looks_like_type(im, last):
                continue
            entries = [im.q(p + 8 * k) for k in range(c)]
            if len(set(entries)) != c or not all(looks_like_type(im, e) for e in entries):
                continue
            best = (p, c, sva + 8 * i)
    return best


def namespace(im, ns):
    out = []
    while ns and len(out) < 16:
        n = im.text(ns)
        if n is None:
            break
        out.insert(0, n)
        ns = im.q(ns + 0x10)
    return out


def fnv1a(s):
    h = 0x811c9dc5
    for c in s.encode('utf-8'):
        h = ((h ^ c) * 0x01000193) & 0xffffffff
    return h


def read_types(im):
    tab = find_table(im)
    if not tab:
        raise SystemExit('no type table found: the layout changed')
    p, c, at = tab
    ptrs = [im.q(p + 8 * k) for k in range(c)]
    index = {v: k for k, v in enumerate(ptrs)}
    types = []
    for k, t in enumerate(ptrs):
        kw = im.u32(t + 0x4c)
        kind = KINDS.get(kw & 0xff, 'kind_%d' % (kw & 0xff))
        inner = im.q(t + 0x38)
        count = im.u32(t + 0x48)
        qn = im.text(t + 0x20)
        e = {'index': k, 'name': im.text(t), 'impactName': im.text(t + 0x10), 'qualifiedName': qn,
             'namespace': namespace(im, im.q(t + 0x30)), 'size': im.u32(t + 0x40), 'alignment': im.u16(t + 0x44),
             'elementAlignment': im.u16(t + 0x46), 'fieldCount': count, 'primitiveType': kind,
             'flags': kw >> 8, 'qualifiedHash': im.u32(t + 0x50), 'internalHash': im.u32(t + 0x54)}
        if inner:
            e['inner'] = index.get(inner)
            if kind == 'STRUCT':
                e['inheritsFrom'] = index.get(inner)
            elif kind in ('STATIC_ARRAY', 'DS_ARRAY', 'BLOB_ARRAY', 'BLOB_OPTIONAL', 'DS_OPTIONAL', 'OBJECT_REFERENCE', 'TYPEDEF'):
                e['elementType'] = index.get(inner)
        if kind == 'STRUCT' and count:
            fp = im.q(t + 0x58)
            sf = {}
            for i in range(count):
                f = fp + 0x30 * i
                sf[im.text(f)] = {'type': index.get(im.q(f + 0x10)), 'dataOffset': im.u32(f + 0x18)}
            e['structFields'] = sf
        if kind in ('ENUM', 'BITMASK8', 'BITMASK16', 'BITMASK32', 'BITMASK64') and count:
            vp = im.q(t + 0x60)
            if vp:
                e['enumValues'] = {im.text(vp + 0x28 * i): struct.unpack('<q', struct.pack('<Q', im.q(vp + 0x28 * i + 0x10)))[0]
                                   for i in range(count)}
        types.append(e)
    bad = sum(1 for t in types if t['qualifiedName'] and t['qualifiedHash'] != fnv1a(t['qualifiedName']))
    return types, at, bad


def build_text(im):
    # the game's own commit text: 40 hex digits followed by a NUL, near a version text
    import re
    m = re.search(rb'(?<![0-9a-f])[0-9a-f]{40}\x00', im.d)
    return m.group(0)[:40].decode() if m else ''


if __name__ == '__main__':
    exe, out = sys.argv[1], sys.argv[2]
    im = Image(exe)
    types, at, bad = read_types(im)
    version = '%s|stamp %08x|%s' % (exe.replace('\\', '/').split('/')[-1], im.stamp, build_text(im))
    json.dump({'version': version, 'types': types}, open(out, 'w'))
    print('%d types (table root at 0x%x), %d hash mismatches, version %s -> %s' % (len(types), at, bad, version, out))
