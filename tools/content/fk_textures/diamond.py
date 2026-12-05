# (2026-12-05) The Diamond Block's textures, made by FlameKit (not game art): seamless (tileable) 2048 px.
# Owner: "a sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond"; then a flat
# slab with gold (14:56), a glitter slab (15:08), a bed of small cut diamonds with gold (15:28), clean clear crystals
# (15:44 "can we just have clean clear diamond like crystals?", "no gold flake or other dark artifacts"; 15:58
# "smaller, finer"), a natural pile of identical cut diamonds (16:08 "the same uniform shape? a clean gemstone look?",
# 16:10 "a more natural arrangement of cut diamonds like that you find in a real deposit"); 16:22 "it needs to look
# like a natural outcropping of diamonds".
# So: diamond crystals growing out of the face in clusters, as crystals grow from an outcrop: each crystal diamond's
# own habit (an octahedron, drawn out along its axis into a point), large ones at a cluster's heart standing up, the
# ones around them smaller and leaning outward from it, small crystals filling between the clusters. Real convex 3D
# shapes drawn from above with a depth buffer (each pixel: the face nearest the eye; its normal is that face's plane,
# softened toward the block's face). All bright: faces toward an even upper-left sky white, those turned away icy
# blue, crisp light face edges, a soft light outline per crystal, the outlines of crystals behind faintly through
# (clear stones), a faint hint of fire on some edges. Nothing dark, no gold, no specks, no rock.
# Writes diamond_{albedo,normal,roughness,height,ao}.png and /tmp/diamond_tiled_4x4.png (the tiling check).
import numpy as np
from PIL import Image
N = 2048
rng = np.random.default_rng(250)


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def point(k):
    """Diamond's crystal drawn out along its axis (z): |x| + |y| + |z|/k <= 1, an octahedron k times as tall as wide."""
    ns, ds = [], []
    for sx in (-1, 1):
        for sy in (-1, 1):
            for sz in (-1, 1):
                n = np.array([sx, sy, sz / k], float)
                ln = np.linalg.norm(n)
                ns.append(n / ln)
                ds.append(1 / ln)
    return np.array(ns), np.array(ds)


def frame(axis, spin):  # a rotation taking z to axis, with a spin about it
    a = axis / np.linalg.norm(axis)
    t = np.array([1.0, 0, 0]) if abs(a[0]) < 0.9 else np.array([0, 1.0, 0])
    u = np.cross(a, t)
    u /= np.linalg.norm(u)
    v = np.cross(a, u)
    cu, su = np.cos(spin), np.sin(spin)
    u, v = u * cu + v * su, -u * su + v * cu
    return np.stack([u, v, a], 1)


# two depth layers: the face nearest the eye (1) and the one behind it (2), with ids; the front face's normal
Z1 = np.full((N, N), -1e9, np.float32)
Z2 = np.full((N, N), -1e9, np.float32)
N1 = np.zeros((N, N, 3), np.float32)
O1 = np.full((N, N), -1, np.int32)
F1 = np.full((N, N), -1, np.int32)
O2 = np.full((N, N), -1, np.int32)
F2 = np.full((N, N), -1, np.int32)


def draw(oid, ns, ds, cx, cy, cz, s, ext=1.75):
    """Draw a convex crystal (planes ns.x <= ds, unit size) scaled by s at (cx, cy, cz), wrapping at the edges: its
    top surface z = min over up-facing planes, inside where that is >= the max over down-facing planes."""
    up = ns[:, 2] > 1e-4
    dn = ns[:, 2] < -1e-4
    side = ~(up | dn)
    R = int(np.ceil(s * ext)) + 1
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


def grow(x, y, z, size, axis, k):
    global oid
    ns, ds = point(k)
    F = frame(np.asarray(axis, float), rng.random() * 2 * np.pi)
    draw(oid, ns @ F.T, ds, x, y, z, size, ext=max(k, 1.0) + 0.2)
    oid += 1


# clusters: 32 growth centres (spread out: each at least 250 px from the others, wrapping), full enough to cover most
# of the face (smaller ones left most of it to the filler; 20 showed as a repeating pattern of blobs when tiled)
centres = []
while len(centres) < 32:
    c = rng.random(2) * N
    if all(min(abs(c[0] - o[0]), N - abs(c[0] - o[0])) ** 2 + min(abs(c[1] - o[1]), N - abs(c[1] - o[1])) ** 2 > 250 ** 2 for o in centres):
        centres.append(c)
for cx, cy in centres:
    for i in range(int(rng.integers(70, 100))):
        r = abs(rng.normal()) * 140  # how far from the heart
        a = rng.random() * 2 * np.pi
        x, y = cx + np.cos(a) * r, cy + np.sin(a) * r
        lean = np.clip(r / 220, 0, 1) * np.radians(65) + rng.normal() * 0.15  # standing at the heart, leaning out further
        axis = (np.cos(a) * np.sin(lean), np.sin(a) * np.sin(lean), np.cos(lean))
        size = (50 - 24 * np.clip(r / 250, 0, 1)) * (0.7 + 0.6 * rng.random())
        grow(x, y, 90 - r * 0.25 + rng.random() * 10, size, axis, 1.4 + 0.8 * rng.random())
# between the clusters: small crystals, pointing roughly up, until nothing is bare
while (O1 < 0).any() and oid < 30000:
    ys, xs = np.nonzero(O1 < 0)
    j = rng.integers(len(ys))
    t = np.radians(50) * rng.random()
    a = rng.random() * 2 * np.pi
    grow(xs[j] + rng.normal() * 6, ys[j] + rng.normal() * 6, rng.random() * 10, 18 + 12 * rng.random(),
         (np.cos(a) * np.sin(t), np.sin(a) * np.sin(t), np.cos(t)), 1.3 + 0.6 * rng.random())
print('crystals', oid, 'uncovered', int((O1 < 0).sum()))
assert (O1 >= 0).all(), 'gaps left: add crystals'

# ---- colour: everything bright ----
nrm = N1 / np.linalg.norm(N1, axis=2, keepdims=True)
# each face's tone from its direction (an even sky light: faces toward the upper left lighter), kept high
light = np.array([-0.35, -0.45, 0.82])
light /= np.linalg.norm(light)
facing = np.clip((nrm * light).sum(2), -1, 1)
tone = 0.74 + 0.25 * facing  # (16:27 owner: depth and dimension) more between lit and turned-away faces; clipped below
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
band = np.exp(-(((xx * np.cos(ang) + yy * np.sin(ang)) % 100 - 50) / 10) ** 2) * (((key * 53) % 100) < 15)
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
c = c * (1 - 0.08 * s2[..., None]) + col('#e9f1fb') * 0.08 * s2[..., None]  # the outlines behind, seen through, faint
# (stronger looked busy with round stones)
glow = soften(e1, 2)
c = c * (1 - 0.45 * glow[..., None]) + col('#ffffff') * 0.45 * glow[..., None]  # crisp light edges in front
c = np.where(e1[..., None], col('#ffffff'), c)
# each stone's outline (where one stone meets another): a soft icy blue line, light (not dark), so every diamond
# reads on its own (white facet edges alone ran the stones together)
eo = np.zeros((N, N), bool)
for ddx, ddy in ((1, 0), (0, 1), (-1, 0), (0, -1)):
    eo |= np.roll(O1, (-ddy, -ddx), (0, 1)) != O1
so = soften(eo, 1)
c = c * (1 - 0.55 * so[..., None]) + col('#a9bdd4') * 0.55 * so[..., None]
# a faint hint of fire along some front edges
fire_on = ((key * 97) % 100) < 18
hue = ((O1 * 37 + F1 * 11) % 100) / 100.0
spec = np.dstack([0.5 + 0.5 * np.cos(2 * np.pi * (hue + k / 3)) for k in range(3)]).astype(np.float32)
fe = soften(e1, 2) * fire_on
c = c * (1 - 0.18 * fe[..., None]) + (0.6 * spec + 0.4) * 0.18 * fe[..., None]
# depth in the colour too: the deeper a crystal lies, the cooler and softer it is (seen through more of the cluster)
lo, hi = np.percentile(Z1, 1), np.percentile(Z1, 99.5)
hn = np.clip((Z1 - lo) / (hi - lo), 0, 1).astype(np.float32)
c = c * (1 - 0.32 * (1 - hn[..., None])) + col('#b4c8de') * 0.32 * (1 - hn[..., None])
c = np.clip(c, 0.6, 1)  # (owner 15:44 "no ... dark artifacts": the deepest stays pale blue-grey)

# ---- normal (softened toward the block's face: calm, still faceted), height, roughness, ao ----
# (16:27 owner "the surface needs to have depth and dimension to it as well, it cannot be flat") every face its full
# tilt (it was softened 55% toward the block face), the full height range (cluster hearts highest, the hollows between
# lowest), and shade in the hollows
nx, ny, nz = nrm[..., 0], nrm[..., 1], np.maximum(nrm[..., 2], 0.08)
ln = np.sqrt(nx * nx + ny * ny + nz * nz)
nx, ny, nz = nx / ln, ny / ln, nz / ln
h = hn


def blur(a, sg):  # periodic gaussian blur (tiles)
    f = np.fft.fftfreq(N)[:, None] ** 2 + np.fft.fftfreq(N)[None, :] ** 2
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * sg * sg * f)).real.astype(np.float32)


hollow = np.clip((blur(h, 10) - h) * 4, 0, 1)  # below its surroundings: in a hollow between crystals
ao = np.clip((0.62 + 0.38 * hn ** 0.7) * (1 - 0.35 * hollow), 0.45, 1).astype(np.float32)
rough = np.full((N, N), 0.05, np.float32)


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
