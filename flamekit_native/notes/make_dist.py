# Dev: builds a channel folder (dist-test or dist) that players' games update from (web_update.hpp).
# Usage: python3 make_dist.py <repository folder> <channel folder name> <built flamekit_native.dll> <its mod.json>
# The folder mirrors emf\mods: flamekit/<the Lua part>, flamekit_native/<the DLL and its mod.json>, and update.txt:
# the version, then "<size> <hash> <path>" per file.
import os, sys, json, shutil
repo, channel, dll, dll_json = sys.argv[1:5]
out = os.path.join(repo, channel)
def fnv(b):
    h = 2166136261
    for c in b: h = ((h ^ c) * 16777619) & 0xffffffff
    return h
if os.path.isdir(out): shutil.rmtree(out)
shutil.copytree(os.path.join(repo, 'flamekit'), os.path.join(out, 'flamekit'))
os.makedirs(os.path.join(out, 'flamekit_native'))
shutil.copyfile(dll, os.path.join(out, 'flamekit_native', 'flamekit_native.dll'))
shutil.copyfile(dll_json, os.path.join(out, 'flamekit_native', 'mod.json'))
# (2026-12-03, owner 10:10: another player's Amethyst Obsidian Block looked like wood) FlameKit's own block textures,
# next to the DLL: never in the update list before, so only games it was copied into by hand had them.
# The updater takes no file over 16 MB (web_update.hpp): the file goes out in parts of 15 MB, fk_textures_1.bin, _2, ...,
# which the DLL (custom_blocks.cpp load_texture_slots, 0.15.572) puts together in order.
tex = os.path.join(repo, 'flamekit_native', 'fk_textures.bin')
assert os.path.isfile(tex), ('flamekit_native/fk_textures.bin is missing: the blocks would look like other blocks. It is not '
                            'in git (over 100 MB): run tools/content/fk_textures/encode.py and copy its output, or join the '
                            'last release\'s parts in order (fk_textures_1.bin, _2, ...) into it')
tb = open(tex, 'rb').read()
assert tb[:4] == b'FKTX', 'flamekit_native/fk_textures.bin is not a FlameKit texture file'
PART = 15 << 20
for i in range(0, len(tb), PART):
    open(os.path.join(out, 'flamekit_native', 'fk_textures_%d.bin' % (i // PART + 1)), 'wb').write(tb[i:i + PART])
version = json.load(open(os.path.join(out, 'flamekit', 'mod.json'), encoding='utf-8-sig'))['version']
assert version == json.load(open(dll_json, encoding='utf-8-sig'))['version'], 'the two parts have different versions'
lines = [version]
for root, dirs, files in os.walk(out):
    dirs.sort()
    for name in sorted(files):
        if name == 'update.txt' and root == out: continue
        full = os.path.join(root, name)
        rel = os.path.relpath(full, out).replace(os.sep, '/')
        b = open(full, 'rb').read()
        lines.append(f'{len(b)} {fnv(b):08x} {rel}')
open(os.path.join(out, 'update.txt'), 'w', newline='\n').write('\n'.join(lines) + '\n')
print(channel, version, len(lines) - 1, 'files')
