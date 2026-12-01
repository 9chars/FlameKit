#!/usr/bin/env python3
"""FlameKit's update checker (2026-12-01; owner 09:14, plan D). Run it on a game exe after a Steam update, BEFORE the
game or server starts with FlameKit: it tells what FlameKit would find in that exe and what it would not.

  python3 -I check_update.py <enshrouded.exe or enshrouded_server.exe> [more exes ...]

It reads the same tables FlameKit uses (no copy to keep in step):
  flamekit_native/src/game_sigs.inc    every place found in the game's code (patterns, the numbers read from them)
  flamekit_native/src/game_layout.cpp  every game data field found by name in the game's type data
and prints, per exe: each signature (found once / NOT FOUND / AMBIGUOUS, the numbers read, CHANGED against 1287369),
each named field (found, moved, NOT FOUND) and a summary of what would be off. Exit code 0: everything found.
"""
import os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, '..', '..', 'flamekit_native', 'src')
sys.path.insert(0, HERE)
import exe_types  # noqa: E402  (the same reader as FlameKit's game_types.cpp)


def parse_sigs():
    text = open(os.path.join(SRC, 'game_sigs.inc'), encoding='utf-8').read()
    text = re.sub(r'//[^\n]*', '', text)
    out = []
    for m in re.finditer(r'FK_SIG\(\s*(\w+)\s*,\s*(\w+)\s*,\s*"([^"]*)"\s*,\s*((?:"[^"]*"\s*)+),\s*([0-9xXa-fA-F]+)\s*,\s*(true|false)\s*\)', text):
        pat = ''.join(re.findall(r'"([^"]*)"', m.group(4)))
        out.append((m.group(1), m.group(2), m.group(3), pat, int(m.group(5), 0), m.group(6) == 'true'))
    return out


def compile_sig(p):
    """-> (regex, captures [(at, size, was or None)])"""
    rx, caps, pos, start = b'', [], 0, None
    toks = re.findall(r'\[|\]|\?\?|[0-9A-Fa-f]{2}', p)
    was = []
    for t in toks:
        if t == '[':
            start, was = pos, []
        elif t == ']':
            size = pos - start
            v = None if None in was else int.from_bytes(bytes(was), 'little', signed=(size != 2))
            caps.append((start, size, v))
            start = None
        elif t == '??':
            rx += b'.'
            pos += 1
            if start is not None: was.append(None)
        else:
            b = int(t, 16)
            if start is not None:
                rx += b'.'
                was.append(b)
            else:
                rx += re.escape(bytes([b]))
            pos += 1
    return re.compile(rx, re.S), caps


class Pe:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        pe = struct.unpack_from('<I', self.d, 0x3c)[0]
        n = struct.unpack_from('<H', self.d, pe + 6)[0]
        so = struct.unpack_from('<H', self.d, pe + 20)[0]
        self.stamp = struct.unpack_from('<I', self.d, pe + 8)[0]
        self.base = struct.unpack_from('<Q', self.d, pe + 24 + 24)[0]
        self.image = struct.unpack_from('<I', self.d, pe + 24 + 56)[0]
        self.secs = []
        for i in range(n):
            name, vs, va, rs, rp = struct.unpack_from('<8sIIII', self.d, pe + 24 + so + 40 * i)
            self.secs.append((name.rstrip(b'\0'), va, vs, rp, rs))
        t = [s for s in self.secs if s[0] == b'.text'][0]
        self.text_va, self.text = t[1], self.d[t[3]:t[3] + min(t[2], t[4])]

    def read_va(self, va, n):
        rva = va - self.base
        for name, sva, vs, rp, rs in self.secs:
            if sva <= rva < sva + max(vs, rs):
                return self.d[rp + rva - sva: rp + rva - sva + n]
        return b''


def check_sigs(pe, server):
    bad = []
    for name, scope, what, pat, offset, rel in parse_sigs():
        if scope == ('kClient' if server else 'kServer'):
            print('  %-18s (not used here)          %s' % (name, what))
            continue
        rx, caps = compile_sig(pat)
        ms = [m.start() for m in rx.finditer(pe.text)][:3]
        if len(ms) != 1:
            status = 'NOT FOUND' if not ms else 'AMBIGUOUS (%d+ matches)' % len(ms)
            print('  %-18s %-24s %s' % (name, status, what))
            bad.append(name)
            continue
        at = ms[0]
        res = pe.base + pe.text_va + at + offset
        if rel:
            res = res + 4 + struct.unpack_from('<i', pe.text, at + offset)[0]
        print('  %-18s found  rva 0x%08x -> 0x%x  %s' % (name, pe.text_va + at, res, what))
        for i, (c, size, was) in enumerate(caps):
            raw = pe.text[at + c: at + c + size]
            v = int.from_bytes(raw, 'little', signed=(size != 2))
            ch = '' if was is None or v == was else '  CHANGED'
            print('      capture %d: 0x%x (1287369: %s)%s' % (i, v, '?' if was is None else hex(was), ch))
    return bad


def parse_layout():
    text = open(os.path.join(SRC, 'game_layout.cpp'), encoding='utf-8').read()
    out = []
    for m in re.finditer(r'\b(OFF|SIZE)\((k\w+),\s*(\w+),\s*"([^"]+)"(?:,\s*"([^"]+)")?,\s*(0x[0-9a-fA-F]+|\d+)\)', text):
        out.append((m.group(1), m.group(2), m.group(3), m.group(4), m.group(5), int(m.group(6), 0)))
    return out


def check_layout(path, server):
    im = exe_types.Image(path)
    types = exe_types.read_types(im)[0]
    by = {t['qualifiedName']: t for t in types}

    def untypedef(t):
        for _ in range(8):
            if t and t.get('primitiveType') == 'TYPEDEF' and t.get('inner') is not None:
                t = types[t['inner']]
        return t

    def field(tname, path):
        t = by.get(tname)
        total = 0
        if not t: return -1
        for part in path.split('.'):
            t = untypedef(t)
            found = None
            while t is not None and found is None:
                f = (t.get('structFields') or {}).get(part)
                if f: found = f
                else: t = types[t['inheritsFrom']] if t.get('inheritsFrom') is not None else None
            if not found: return -1
            total += found['dataOffset']
            t = types[found['type']]
        return total

    off_groups = set()
    for kind, group, var, tname, path, was in parse_layout():
        if server and group == 'kMenu': continue
        if kind == 'SIZE':
            v = by[tname]['size'] if tname in by else -1
            what = tname + ' (size)'
        else:
            v = -1
            for alt in path.split('|'):
                v = field(tname, alt)
                if v >= 0: break
            what = tname + ' ' + path
        if v < 0:
            print('  NOT FOUND  %-14s %s' % (group, what))
            off_groups.add(group)
        elif v != was:
            print('  moved      %-14s %s: 0x%x (1287369: 0x%x)' % (group, what, v, was))
    return off_groups


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    worst = 0
    for path in sys.argv[1:]:
        pe = Pe(path)
        # a dedicated server's exe has no UI: its FbUiCrafting has no fields
        server = 'server' in os.path.basename(path).lower() or b'FbUiCraftingRecipeGroup' not in pe.d
        print('=== %s  (build id %08x-%08x, %s)' % (path, pe.stamp, pe.image, 'dedicated server' if server else "the player's game"))
        print('-- code signatures (game_sigs.inc):')
        bad = check_sigs(pe, server)
        print('-- named game fields (game_layout.cpp):')
        off = check_layout(path, server)
        print('-- summary: %d signatures not found%s; field groups off: %s' % (
            len(bad), (' (' + ', '.join(bad) + ')') if bad else '', ', '.join(sorted(off)) or 'none'))
        if bad or off: worst = 1
    return worst


if __name__ == '__main__':
    sys.exit(main())
