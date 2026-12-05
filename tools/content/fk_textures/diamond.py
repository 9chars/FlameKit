# (2026-12-05, owner 14:29 "it would be nice to add a new material type maybe"; his answer "I would like you to make a
# sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond") The Diamond Block's
# textures, made by FlameKit (not game art): seamless (tileable) 2048 px. Writes diamond_{albedo,normal,roughness,
# height,ao}.png.
#
# A mosaic of cut diamond pieces: each piece (a cell of a periodic, jittered Voronoi layout, so the pieces are about the
# same size and no one piece marks the tile) is cut like the top of a gem: a flat table in its middle and a ring of
# crown facets around it, each facet a flat plane sloping outward with its own tilt. The sparkle comes from the
# surface: every facet is flat and nearly mirror-smooth (roughness about 0.03) and tilted differently, so each catches
# the light on its own as the view moves. Colour: near-white with a cool tint, the facets bright or steel grey (a cut
# diamond shows its surroundings in light and dark facets), faint spectral "fire" on a few, crisp light lines on the
# facet edges and dark grooves between the pieces, tiny white glints at some facet corners. No feature bigger than a
# piece (owner 2026-12-01 on the Jade Marble: nothing may mark the tile when it repeats).
import numpy as np
from PIL import Image
from scipy.spatial import cKDTree
N = 2048
rng = np.random.default_rng(2051)


def blur(a, s):  # periodic gaussian blur (tiles)
    f = np.fft.fftfreq(N)[:, None] ** 2 + np.fft.fftfreq(N)[None, :] ** 2
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], s) for i in range(a.shape[2])])
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * s * s * f)).real.astype(np.float32)


# ---- the pieces: a jittered grid of seeds (even sizes), periodic Voronoi ----
G = 17                       # pieces across the tile (about 120 px each)
cell = N / G
gy, gx = np.mgrid[0:G, 0:G]
seeds = np.stack([(gx + 0.5 + (rng.random((G, G)) - 0.5) * 0.85) * cell,
                  (gy + 0.5 + (rng.random((G, G)) - 0.5) * 0.85) * cell], -1).reshape(-1, 2) % N
K = len(seeds)
tiled = np.concatenate([seeds + np.array([ox, oy]) * N for ox in (-1, 0, 1) for oy in (-1, 0, 1)])
owner = np.tile(np.arange(K), 9)
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
pts = np.stack([xx.ravel() + 0.5, yy.ravel() + 0.5], 1)
d, ix = cKDTree(tiled).query(pts, k=2)
cid = owner[ix[:, 0]].reshape(N, N)
near = tiled[ix[:, 0]]
dx = (pts[:, 0] - near[:, 0]).reshape(N, N)   # from the piece's middle (periodic)
dy = (pts[:, 1] - near[:, 1]).reshape(N, N)
d1 = d[:, 0].reshape(N, N)
b = ((d[:, 1] - d[:, 0]) * 0.5).reshape(N, N)  # about the distance to the piece's edge
rr = d1 / np.maximum(d1 + b, 1e-3)              # 0 in the middle, 1 at the edge

# ---- each piece's cut: a table (flat middle) and nsec crown facets around it ----
nsec = rng.integers(6, 10, K)                  # 6..9 crown facets
off = rng.random(K) * 2 * np.pi                # where the first facet begins
table = 0.30 + 0.16 * rng.random(K)            # the table's size (of the way to the edge)
slope = 0.32 + 0.22 * rng.random(K)            # how steeply the crown falls away (tan of the angle)
ttilt = rng.normal(size=(K, 2)) * 0.05         # the table's own small tilt
ang = np.arctan2(dy, dx)
ns = nsec[cid]
sec = np.floor(((ang - off[cid]) % (2 * np.pi)) / (2 * np.pi / ns)).astype(np.int32)
# the crown facet's outward direction: the middle of its sector
bis = off[cid] + (sec + 0.5) * (2 * np.pi / ns)
bx, by = np.cos(bis), np.sin(bis)
# the table: a polygon, one straight side per crown facet (where the outward distance along the facet's middle reaches
# `table` of the piece's own radius)
reach = np.bincount(cid.ravel(), weights=(d1 + b).ravel(), minlength=K) / np.maximum(np.bincount(cid.ravel(), minlength=K), 1)
along = dx * bx + dy * by
in_table = along < table[cid] * reach[cid]
# every facet: its id (piece * 16 + facet; 15 the table) and its own small jitter
fid = np.where(in_table, cid * 16 + 15, cid * 16 + sec)
NF = K * 16
fj = rng.normal(size=(NF, 2)).astype(np.float32) * 0.06  # each facet's tilt differs a little from the plan
fb = rng.random(NF).astype(np.float32)                    # each facet's brightness
s = slope[cid]
# the height's gradient on each facet (flat planes): the table nearly level; a crown facet falls outward
gxh = np.where(in_table, ttilt[cid, 0], -s * bx) + fj[fid, 0]
gyh = np.where(in_table, ttilt[cid, 1], -s * by) + fj[fid, 1]
nz = 1 / np.sqrt(gxh ** 2 + gyh ** 2 + 1)
nx, ny = -gxh * nz, -gyh * nz
# height: the table high, the crown falling to the piece's edge, the grooves between pieces lowest
crown = np.clip((along / reach[cid] - table[cid]) / np.maximum(1 - table[cid], 1e-3), 0, 1)
h = 1.0 - 0.55 * crown

# ---- the edges: light lines between facets, dark grooves between pieces ----
def changes(a):
    return ((a != np.roll(a, 1, 0)) | (a != np.roll(a, 1, 1)) | (a != np.roll(a, -1, 0)) | (a != np.roll(a, -1, 1))).astype(np.float32)
groove = np.clip(blur(changes(cid), 0.7) * 1.8, 0, 1)
facet_edge = np.clip(blur(changes(fid) * (1 - changes(cid)), 0.55) * 1.5, 0, 1)
h = h - 0.35 * groove

# ---- colour ----
def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32)
def lerp(a, c2, t):
    t = np.clip(t, 0, 1)[..., None]
    return a * (1 - t) + c2 * t
white = col('#f2f6fc')
steel = col('#6a7480')
# a diamond shows its surroundings: most facets bright, some pale grey, a few steel grey (contrast, but bright from afar:
# with a fifth of them dark the 4x4 tiling read as grey granite)
kind = fb[fid]
bright = np.where(kind < 0.07, 0.25 + kind, np.where(kind < 0.30, 0.62 + 0.5 * kind, 0.86 + 0.14 * kind))
bright = np.where(in_table, np.maximum(bright, 0.82), bright)
bright = np.clip(bright + 0.08 * (nz ** 6 - 0.9), 0, 1)
c = lerp(steel, white, bright)
# a gentle gradient across each facet (light falling through the stone), along its tilt
grad = (dx * gxh + dy * gyh) / cell
c = c * (1 + 0.12 * np.clip(grad, -1, 1))[..., None]
# fire: a faint spectral tint on a few crown facets, stronger toward the piece's edge
fire_on = ((rng.random(NF) < 0.10)[fid]) & (~in_table)
hue = (rng.random(NF)[fid] + 0.25 * crown) % 1.0
spec = np.stack([0.5 + 0.5 * np.cos(2 * np.pi * (hue - k / 3)) for k in range(3)], -1) * 255
c = np.where(fire_on[..., None], c * (1 - 0.12 * crown[..., None]) + spec * 0.12 * crown[..., None], c)
# the edges: thin light lines on the facet edges (polished cuts), narrow dark seams between pieces
c = lerp(c, col('#ffffff'), facet_edge * 0.45)
c = lerp(c, col('#3a414b'), groove * 0.65)
# sparkles: a small four-pointed star at some of the points where three pieces meet
a0, a1, a2 = cid, np.roll(cid, 1, 0), np.roll(cid, 1, 1)
triple = (a0 != a1) & (a0 != a2) & (a1 != a2)
ty, tx = np.nonzero(triple)
keep = rng.random(len(ty)) < 0.22
star = np.zeros((N, N), np.float32)
for y0, x0, L in zip(ty[keep], tx[keep], 5 + rng.random(keep.sum()) * 9):
    for k in range(-int(L), int(L) + 1):
        w = (1 - abs(k) / (L + 1)) ** 2
        for yy_, xx_ in ((y0 + k, x0), (y0, x0 + k)):
            star[yy_ % N, xx_ % N] = max(star[yy_ % N, xx_ % N], w)
star = np.clip(blur(star, 0.7) * 1.6, 0, 1)
c = lerp(c, col('#ffffff'), star)
c = np.clip(c, 0, 255)

# ---- the rest ----
h = (h - h.min()) / (h.max() - h.min())
rough = 0.025 + 0.02 * fb[fid] + 0.16 * groove + 0.03 * facet_edge
ao = 1 - 0.22 * groove - 0.06 * crown


def save(a, name, mode):
    Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), mode).save(f'diamond_{name}.png')


save(c, 'albedo', 'RGB')
save(np.dstack([(nx + 1) * 127.5, (ny + 1) * 127.5, (nz + 1) * 127.5]), 'normal', 'RGB')
save(rough * 255, 'roughness', 'L')
save(h * 255, 'height', 'L')
save(ao * 255, 'ao', 'L')
# a 4x4 tiling at a quarter size, to look for a pattern (not used by the game)
small = Image.fromarray(c.astype(np.uint8)).resize((512, 512), Image.LANCZOS)
tile = Image.new('RGB', (2048, 2048))
for i in range(4):
    for j in range(4):
        tile.paste(small, (i * 512, j * 512))
tile.save('/tmp/diamond_tiled_4x4.png')
print('ok', K, 'pieces')
