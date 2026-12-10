# (2026-12-10, owner 11:50 with a picture of green-to-black glazed subway tiles: "one more block to make: "Ministry
# Magic Block": Bright Neon Green fades to Black in subway tile style should match the image I've provided. Fade should
# randomly alternate from left to right, top to bottom, and diagonal from bottom left to upper right. Should be high
# gloss finish and doesn't need any decorative style pieces. Should emit a deep strong warm green glow. The ceiling
# texture can remain the subway tile style, but the floor should be a square, reflective, dark green polished
# checkered tile") The Ministry Magic Block's textures, made by FlameKit (the owner's picture only as the style):
#   mmb_wall    the walls, the ceilings, the edge and variation sets: glazed subway tiles (2:1, running bond, 8 across
#               and 16 rows a tile), white grout; each tile neon green fading to black, its way picked at random:
#               left / right, top / bottom or diagonal (bottom left / upper right), from either end; rounded glazed
#               edges (normal map), high gloss; _emissive: a strong warm green glow, the tile's own green. 2048 px.
#   mmb_floor   the floors: square dark green polished tiles in a checker (8 x 8 a tile), a fine stone cloud in each,
#               thin dark grout, mirror-polished. 1024 px.
import numpy as np
from PIL import Image

N = 2048


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def blur(a, s):
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], s) for i in range(a.shape[2])])
    n = a.shape[0]
    f = np.fft.fftfreq(n)[:, None] ** 2 + np.fft.fftfreq(n)[None, :] ** 2
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * s * s * f)).real.astype(np.float32)


def noise(n, seed, size):
    r = np.random.default_rng(seed)
    z = blur(r.normal(size=(n, n)).astype(np.float32), size)
    return (z - z.min()) / (z.max() - z.min())


def normal_from(h, strength):
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    nz = 1 / np.sqrt(gx * gx + gy * gy + 1)
    return np.dstack([(-gx * nz + 1) * 127.5, (-gy * nz + 1) * 127.5, (nz + 1) * 127.5])


def ao_from(h, s=6, k=3.0):
    return np.clip(1 - np.clip((blur(h, s) - h) * k, 0, 1) * 0.6, 0.35, 1)


def save(prefix, alb, h, strength, rough, ao, flat_h=None):
    Image.fromarray(np.clip(alb * 255, 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_albedo.png')
    Image.fromarray(np.clip(normal_from(h, strength), 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_normal.png')
    Image.fromarray(np.clip(rough * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_roughness.png')
    hs = np.full_like(h, flat_h) if flat_h is not None else h
    Image.fromarray(np.clip(np.round(hs * 255), 0, 255).astype(np.uint8), 'L').save(f'{prefix}_height.png')
    Image.fromarray(np.clip(ao * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_ao.png')


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


# ================= the wall: glazed subway tiles =================
COLS, ROWS = 8, 16
TW, TH = N / COLS, N / ROWS          # 256 x 128 px
GROUT = 7.0                          # px
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
row = np.floor(yy / TH)
xo = xx + (row % 2) * TW / 2        # running bond: every other row half a tile across
colm = np.floor(xo / TW) % COLS
u = (xo % TW) / TW                   # 0..1 across the tile (left -> right)
v = (yy % TH) / TH                   # 0..1 down the tile (top -> bottom)
tid = (row * COLS + colm).astype(int)
rng = np.random.default_rng(246)
nt = ROWS * COLS
way = rng.integers(0, 3, nt)         # 0 left / right, 1 top / bottom, 2 diagonal (bottom left / upper right)
flip = rng.integers(0, 2, nt)        # which end is bright
peak = rng.uniform(0.70, 0.85, nt)    # each tile a little brighter or softer
reach = rng.uniform(0.75, 1.05, nt)  # how far the green runs before the black
w_, f_, p_, r_ = way[tid], flip[tid], peak[tid], reach[tid]
t = np.where(w_ == 0, u, np.where(w_ == 1, v, (u + (1 - v)) / 2))  # 0 at the start (left, top, bottom left)
t = np.where(f_ == 1, 1 - t, t)
glow = np.clip(1 - t / r_, 0, 1) ** 1.7 * p_    # bright green at the start, to black
NEON, LIME, DEEP, BLACK = col('#22b81c'), col('#6fd84a'), col('#0a3a0c'), col('#010301')   # (11:57 "the neon green is way too strong": softer, less saturated)
g3 = glow[..., None]
tile = BLACK + (DEEP - BLACK) * np.clip(g3 * 2.2, 0, 1) + (NEON - DEEP) * np.clip(g3 * 1.6 - 0.35, 0, 1)
tile = tile + (LIME - NEON) * np.clip(g3 * 2.5 - 2.0, 0, 1) * 0.3   # the hottest end toward yellow-green (glaze light)
# the glaze: a faint cloud in it, as fired glaze has
tile = tile * (0.95 + 0.1 * noise(N, 247, 18)[..., None])
# the grout and the rounded edges
ex = np.minimum(u, 1 - u) * TW       # px to the tile's side edges
ey = np.minimum(v, 1 - v) * TH       # and to its top / bottom
edge = np.minimum(ex, ey)
grout = np.clip((GROUT / 2 + 0.7 - edge) / 1.4, 0, 1)      # 1 in the grout
# (11:58 "make it look like bricks when you build it on to the cube") the tiles stand out of the wall like bricks: a
# deep grout groove, a wide rounded rim, each tile a touch tilted and its face a little uneven (hand-laid), all in the
# normal map and the AO (the height stays flat, FLAT_H: the game picks the wall and edge sets by height, mjw.py).
round_ = smooth(GROUT / 2, GROUT / 2 + 16, edge) ** 0.7     # 0 at the edge -> 1 in (the tile's rounded rim)
GROUT_C = col('#f2f3ef')   # (11:57 "the lines between the tiles need to be white")
wall = tile * (1 - grout[..., None]) + GROUT_C * (0.85 + 0.15 * noise(N, 248, 1.5)[..., None]) * grout[..., None]
tx_, ty_ = rng.normal(0, 0.03, nt)[tid], rng.normal(0, 0.03, nt)[tid]   # each tile's tilt
face = 0.03 * noise(N, 249, 40) + tx_ * (u - 0.5) + ty_ * (v - 0.5)
h = 0.20 + (0.55 + face) * round_ * (1 - grout)
rough = 0.05 * (1 - grout) + 0.75 * grout
ao = np.clip(0.8 + 0.2 * smooth(GROUT / 2 - 1, GROUT / 2 + 14, edge), 0, 1)   # a little shade into the groove (the grout stays white)
save('mmb_wall', wall, h, 7.0, rough, ao, flat_h=0.38)
# the glow: the tile's own green, strong, warmed toward yellow-green; the grout none
WARM = col('#3fd02a')
emis = (tile * 0.6 + WARM * (glow ** 1.3)[..., None] * 0.35) * (1 - grout[..., None])
Image.fromarray(np.clip(emis * 255, 0, 255).astype(np.uint8), 'RGB').save('mmb_wall_emissive.png')
# high gloss (as the Diamond Block, diamond.py): glazed tiles full reflectance; the grout matte
Image.fromarray(np.clip((1 - grout * 0.75) * 255, 0, 255).astype(np.uint8), 'L').save('mmb_wall_reflectance.png')

# ================= the floor: polished dark green checker (1024 px) =================
M = 1024
my, mx = np.mgrid[0:M, 0:M].astype(np.float32)
SQ = M / 8
ci = (np.floor(mx / SQ) + np.floor(my / SQ)) % 2
DARK_A, DARK_B = col('#0f4423'), col('#05200f')
cloud = noise(M, 251, 30) * 0.6 + noise(M, 252, 6) * 0.4
base = np.where(ci[..., None] > 0.5, DARK_A, DARK_B)
floor = base * (0.85 + 0.25 * cloud[..., None])          # a soft stone cloud, no veins (polished, even)
fu, fv = (mx % SQ) / SQ, (my % SQ) / SQ
fedge = np.minimum(np.minimum(fu, 1 - fu), np.minimum(fv, 1 - fv)) * SQ
fgrout = np.clip((2.0 - fedge) / 1.0, 0, 1)
floor = floor * (1 - fgrout[..., None]) + col('#020a05') * fgrout[..., None]
fh = 0.5 - 0.3 * fgrout + 0.08 * smooth(1.5, 4, fedge) * (1 - fgrout)
save('mmb_floor', floor, fh, 3.0, 0.03 + 0.02 * cloud + 0.6 * fgrout, np.clip(1 - 0.4 * fgrout, 0.5, 1))
Image.fromarray(np.full((512, 512), 255, np.uint8), 'L').save('mmb_floor_reflectance.png')   # mirror-polished
print('ok')
