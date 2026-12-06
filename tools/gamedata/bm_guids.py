# (2026-12-05, the Marijuana Wallpaper) building-material inspector; usage at the top. kfc.py: tools/gamedata/kfc.py
# Prints VoxelWorldResource.materialGuids for the given material numbers. Read only.
import sys, struct, uuid
game, kfcpy = sys.argv[1], sys.argv[2]; want = [int(a) for a in sys.argv[3:]]
sys.argv = [kfcpy, game]
exec(open(kfcpy).read())
W = bytes([0xdb,0xea,0x9f,0x50,0x60,0x4c,0x5f,0x42,0x9c,0x7c,0xde,0xee,0xfd,0x9b,0x69,0x20])
for i in range(n):
    g, t, part = key(i)
    if t == 0x75f48072 and part == 0 and g == W:
        w = resource_at(i)
        for m in want: print(m, uuid.UUID(bytes_le=w[0x1c + m * 16: 0x1c + m * 16 + 16]))
