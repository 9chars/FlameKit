#!/usr/bin/env python3
"""Release check: does a player's install get everything the tested game has? (2026-12-03)

Owner 10:15 "I fail to understand why you wouldn't include that as a documented step when deploying an update": the
block textures (fk_textures.bin) were copied by hand into the owner's game, so every test looked right, while the
release never carried them and every other player's game drew those blocks with another texture.

Usage: python3 check_install.py <channel>/update.txt <game folder>\\emf\\mods

Compares the files FlameKit is made of in the tested game (code, data, sounds, pictures, the DLL) with the release's
signed list (update.txt: "<size> <fnv1a32> <path>" per file):
  MISSING FROM RELEASE   the game has it, players would not get it  -> the release is NOT ready
  DIFFERENT              the game's copy is not the release's       -> the game was not tested with this release
  NOT IN THE GAME        the release has it, the game does not      -> the game was not tested with this release
Runtime files (logs, settings, state, backups) are left out by name. Exit code 1 when anything is MISSING FROM RELEASE.
"""
import os
import sys

# what FlameKit is made of (anything else in the folders is written by the game at run time)
PART_EXT = {'.lua', '.dll', '.bin', '.wav', '.ogg', '.png', '.dds', '.json', '.md'}
# written at run time or kept by hand as backups
SKIP_PARTS = ('.old', '.before', '.upd', '.bak', '_before_', '.prev')
SKIP_DIRS = {'logs', 'flamekit_update', '__pycache__', '_to_delete'}
# made in the game at run time although their extension says "part" (name: reason)
RUNTIME = {
    'ui_features.dat': 'written by core/kit.lua',
}
# the Lua part's saved state: every .json but mod.json (junk_list, seen_version, npc_admins, spawn_nodes_client, ...)
RUNTIME_JSON = True
# test logs of local diagnostic builds (HANDOFF 2026-12-01 18:05 chunk store test)
RUNTIME_PREFIX = ('fk_chunk_store_',)
# known, explained differences (path: reason); keep this list short and dated
KNOWN = {
    'flamekit_native/fk_textures.bin': 'the hand-copied textures before 0.15.572 (now fk_textures_1..n.bin); ignored once the parts are there',
}


def fnv(b):
    h = 2166136261
    for c in b:
        h = ((h ^ c) * 16777619) & 0xffffffff
    return h


def main():
    listing, mods = sys.argv[1], sys.argv[2]
    lines = open(listing, encoding='utf-8').read().split('\n')
    version = lines[0].strip()
    release = {}
    for l in lines[1:]:
        if not l.strip():
            continue
        size, h, path = l.split(' ', 2)
        release[path] = (int(size), int(h, 16))
    game = {}
    for top in ('flamekit', 'flamekit_native'):
        root = os.path.join(mods, top)
        for d, dirs, files in os.walk(root):
            dirs[:] = sorted(x for x in dirs if x not in SKIP_DIRS)
            for name in sorted(files):
                low = name.lower()
                if os.path.splitext(low)[1] not in PART_EXT or any(s in low for s in SKIP_PARTS) or name in RUNTIME:
                    continue
                if (RUNTIME_JSON and low.endswith('.json') and low != 'mod.json') or low.startswith(RUNTIME_PREFIX):
                    continue
                full = os.path.join(d, name)
                rel = os.path.relpath(full, mods).replace(os.sep, '/')
                game[rel] = full
    missing, different, absent, known = [], [], [], []
    for rel, full in sorted(game.items()):
        if rel not in release:
            (known if rel in KNOWN else missing).append(rel)
            continue
        b = open(full, 'rb').read()
        if (len(b), fnv(b)) != release[rel]:
            different.append(rel)
    for rel in sorted(release):
        if rel not in game and not os.path.isfile(os.path.join(mods, rel.replace('/', os.sep))):
            absent.append(rel)
    print('release v%s: %d files; the game: %d FlameKit files' % (version, len(release), len(game)))
    for title, items in (('MISSING FROM RELEASE (players would not get it)', missing), ('DIFFERENT (not the release\'s copy)', different),
                         ('NOT IN THE GAME (the release has it)', absent)):
        print('%s: %d' % (title, len(items)))
        for i in items:
            print('   ' + i)
    for i in known:
        print('known: %s: %s' % (i, KNOWN[i]))
    if missing:
        print('NOT READY: every file the tested game has must be in the release (or listed in KNOWN with a reason)')
        sys.exit(1)
    print('ok: nothing the tested game has is left out of the release')


if __name__ == '__main__':
    main()
