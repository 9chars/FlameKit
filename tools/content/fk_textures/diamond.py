# (2026-12-05) The Diamond Block's textures, made by FlameKit (not game art): seamless (tileable) 2048 px.
# Owner: "a sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond"; then a flat
# slab with gold (14:56), a glitter slab (15:08), a bed of small cut diamonds with gold (15:28); 15:44 "that did not
# turn out very well at all. can we just have clean clear diamond like crystals?", "no gold flake or other dark
# artifacts".
# So: large, clean, clear crystals in diamond's own habit (octahedra, some with their corners cut by cube faces),
# packed edge to edge, each at a random 3D angle, drawn from above with a depth buffer (each pixel: the crystal face
# nearest the eye; its normal is that face's plane, softened toward the block's face so the block stays calm). Clear,
# not solid: the edges of the crystal BEHIND each face show faintly through it (a second depth layer). Every face is
# bright: icy white with a cool tint that shifts with the face's direction, a soft gradient across it (light inside
# glass), crisp light edges, a faint hint of fire along some edges. Nothing dark, no flakes, no specks.
# Writes diamond_{albedo,normal,roughness,height,ao}.png and /tmp/diamond_tiled_4x4.png (the tiling check).
import numpy as np
from PIL import Image
N = 2048
rng = np.random.default_rng(250)


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def crystal(r):
    """Diamond's crystal: an octahedron (|x|+|y|+|z| <= 1), on 40% of them the corners cut by cube faces."""
    ns = [np.array([sx, sy, sz]) / np.sqrt(3) for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)]
    ds = [1 / np.sqrt(3)] * 8
    if r.random() < 0.4:
        cut = 0.62 + 0.25 * r.random()
        for k in range(3):
            for sgn in (-1, 1):
                n = np.zeros(3)
                n[k] = sgn
                ns.append(n)
                ds.append(cut)
    return np.array(ns), np.array(ds)


def rot(r):  # a uniformly random 3D rotation (unit quaternion)
    q = r.normal(size=4)
    q /= np.linalg.norm(q)
    w, x, y, z = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


# two depth layers: the face nearest the eye (1) and the one behind it (2), with ids; the front face's normal
Z1 = np.full((N, N), -1e9, np.float32)
Z2 = np.full((N, N), -1e9, np.float32)
N1 = np.zeros((N, N, 3), np.float32)
O1 = np.full((N, N), -1, np.int32)
F1 = np.full((N, N), -1, np.int32)
O2 = np.full((N, N), -1, np.int32)
F2 = np.full((N, N), -1, np.int32)


def draw(oid, ns, ds, cx, cy, cz, s):
    """Draw a convex crystal (planes ns.x <= ds, unit size) scaled by s at (cx, cy, cz), wrapping at the edges: its
    top surface z = min over up-facing planes, inside where that is >= the max over down-facing planes."""
    up = ns[:, 2] > 1e-4
    dn = ns[:, 2] < -1e-4
    side = ~(up | dn)
    R = int(np.ceil(s * 1.75)) + 1
    for ox in (-N, 0, N):
        for oy in (-N, 0, N):
            x0, y0 = int(np.floor(cx + ox)) - R, int(np.floor(cy + oy)) - R
            x1, y1 = x0 + 2 * R + 1, y0 + 2 * R + 1
            if x1 <= 0 or y1 <= 0 or x0 >= N or y0 >= N:
                continue
            xa, xb, ya, yb = max(x0, 0), min(x1, N), max(y0, 0), min(y1, N)
            yy, xx = np.mgrid[ya:yb, xa:xb].astype(np.float32)
            u = (xx + 0.5 - (cx + ox)) / s
            v = (yy + 0.5 - (cy + oy)) / s
            zt = (ds[up, None, None] - ns[up, 0, None, None] * u - ns[up, 1, None, None] * v) / ns[up, 2, None, None]
            top = zt.min(0)
            which = np.flatnonzero(up)[zt.argmin(0)]
            inside = np.ones_like(top, bool)
            if dn.any():
                zb = (ds[dn, None, None] - ns[dn, 0, None, None] * u - ns[dn, 1, None, None] * v) / ns[dn, 2, None, None]
                inside &= top >= zb.max(0)
            if side.any():
                inside &= ((ns[side, 0, None, None] * u + ns[side, 1, None, None] * v) <= ds[side, None, None]).all(0)
            zw = cz + top * s
            sl = (slice(ya, yb), slice(xa, xb))
            z1, z2 = Z1[sl], Z2[sl]
            front = inside & (zw > z1)
            behind = inside & ~front & (zw > z2)
            # what was in front moves behind
            Z2[sl] = np.where(front, z1, np.where(behind, zw, z2))
            O2[sl] = np.where(front, O1[sl], np.where(behind, oid, O2[sl]))
            F2[sl] = np.where(front, F1[sl], np.where(behind, which, F2[sl]))
            Z1[sl] = np.where(front, zw, z1)
            O1[sl] = np.where(front, oid, O1[sl])
            F1[sl] = np.where(front, which, F1[sl])
            N1[sl] = np.where(front[..., None], ns[which], N1[sl])


oid = 0
# crystals radius 24-64 px (15:58 owner "make it smaller, finer diamonds": they were 70-190): 6000 at random places,
# then more on what is still bare until nothing is
def one(x, y):
    global oid
    s = 24 * (64 / 24) ** rng.random()
    ns, ds = crystal(rng)
    draw(oid, ns @ rot(rng).T, ds, x, y, rng.random() * 20, s)
    oid += 1


for i in range(6000):
    one(rng.random() * N, rng.random() * N)
while (O1 < 0).any() and oid < 20000:
    ys, xs = np.nonzero(O1 < 0)
    j = rng.integers(len(ys))
    one(xs[j] + rng.normal() * 7, ys[j] + rng.normal() * 7)
print('crystals', oid, 'uncovered', int((O1 < 0).sum()))
assert (O1 >= 0).all(), 'gaps left: add crystals'

# ---- colour: everything bright ----
nrm = N1 / np.linalg.norm(N1, axis=2, keepdims=True)
# each face's tone from its direction (an even sky light: faces toward the upper left lighter), kept high
light = np.array([-0.35, -0.45, 0.82])
light /= np.linalg.norm(light)
facing = np.clip((nrm * light).sum(2), -1, 1)
tone = 0.86 + 0.13 * facing  # 0.73 .. 0.99: never dark
key = (O1.astype(np.int64) * 131 + F1 * 7919) % 1000003
h1 = ((key * 2654435761) % 4294967296) / 4294967296.0
cool = np.clip(0.15 + 0.55 * (1 - facing), 0, 1)[..., None]  # faces turned away from the light icy blue
c = col('#ffffff')[None, None, :] * (1 - cool) + col('#c4dcf5')[None, None, :] * cool
c = c * tone[..., None] * (0.97 + 0.05 * h1[..., None])
# light inside glass: a soft gradient across each face
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
grad = np.sin((xx * 0.7 + yy * 0.5) * 2 * np.pi / 90 + h1 * 6.28) * 0.5 + 0.5
c = c * (0.96 + 0.06 * grad[..., None])
# a soft bright reflection band across about a third of the faces (as on glass), along each face's own direction
ang = h1 * np.pi
band = np.exp(-(((xx * np.cos(ang) + yy * np.sin(ang)) % 100 - 50) / 10) ** 2) * (((key * 53) % 100) < 35)
c = c * (1 - 0.5 * band[..., None]) + col('#ffffff') * 0.5 * band[..., None]


def edges(O, F):  # where one face (or crystal) meets another
    e = np.zeros((N, N), bool)
    for dx, dy in ((1, 0), (0, 1)):
        e |= (np.roll(O, (-dy, -dx), (0, 1)) != O) | (np.roll(F, (-dy, -dx), (0, 1)) != F)
    return e


def soften(e, passes):  # widen a 1 px line into a soft one (wrapping)
    a = e.astype(np.float32)
    for _ in range(passes):
        a = (a * 2 + np.roll(a, 1, 0) + np.roll(a, -1, 0) + np.roll(a, 1, 1) + np.roll(a, -1, 1)) / 6
    return a


e1 = edges(O1, F1)
e2 = edges(O2, np.zeros_like(F2)) & (O2 >= 0)  # only the outlines of the crystals behind (all facets was busy)
s2 = soften(e2, 1)
c = c * (1 - 0.16 * s2[..., None]) + col('#e9f1fb') * 0.16 * s2[..., None]  # the edges behind, seen through
c = c + 0.04 * e2[..., None]  # (fainter since the crystals are small: denser lines)
glow = soften(e1, 2)
c = c * (1 - 0.45 * glow[..., None]) + col('#ffffff') * 0.45 * glow[..., None]  # crisp light edges in front
c = np.where(e1[..., None], col('#ffffff'), c)
# a faint hint of fire along some front edges
fire_on = ((key * 97) % 100) < 18
hue = ((O1 * 37 + F1 * 11) % 100) / 100.0
spec = np.dstack([0.5 + 0.5 * np.cos(2 * np.pi * (hue + k / 3)) for k in range(3)]).astype(np.float32)
fe = soften(e1, 2) * fire_on
c = c * (1 - 0.18 * fe[..., None]) + (0.6 * spec + 0.4) * 0.18 * fe[..., None]
c = np.clip(c, 0.66, 1)  # (owner 15:44 "no ... dark artifacts")

# ---- normal (softened toward the block's face: calm, still faceted), height, roughness, ao ----
k = 0.55
nx, ny, nz = nrm[..., 0] * k, nrm[..., 1] * k, 1 - k + nrm[..., 2] * k
ln = np.sqrt(nx * nx + ny * ny + nz * nz)
nx, ny, nz = nx / ln, ny / ln, nz / ln
lo, hi = np.percentile(Z1, 1), np.percentile(Z1, 99.5)
h = (0.4 + 0.2 * np.clip((Z1 - lo) / (hi - lo), 0, 1)).astype(np.float32)
rough = np.full((N, N), 0.05, np.float32)
ao = np.ones((N, N), np.float32)


def save(a, name, mode):
    Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), mode).save(f'diamond_{name}.png')


save(c * 255, 'albedo', 'RGB')
save(np.dstack([(nx + 1) * 127.5, (ny + 1) * 127.5, (nz + 1) * 127.5]), 'normal', 'RGB')
save(rough * 255, 'roughness', 'L')
save(h * 255, 'height', 'L')
save(ao * 255, 'ao', 'L')
img = Image.open('diamond_albedo.png')
tile = Image.new('RGB', (4 * N, 4 * N))
for i in range(4):
    for j in range(4):
        tile.paste(img, (i * N, j * N))
tile.resize((2048, 2048), Image.LANCZOS).save('/tmp/diamond_tiled_4x4.png')
print('ok')
