# (2026-12-05) The Diamond Block's textures, made by FlameKit (not game art): seamless (tileable) 2048 px.
# Owner: "a sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond"; 14:56 "flat cut
# like a completely flat solid block of diamond. maybe add some gold flakes and natural mineral particles"; 15:08
# "anyway to make the block itself sparkle?"; 15:28 after the sparkling slab: "break away from this approach and try
# something different, like a surface of small cut diamonds randomly in all directions all with small surfaces to
# reflect light from. include the specs of gold if possible".
# So: a bed of small brilliant-cut diamonds, each a real convex 3D gem (table, 8 bezel, 8 star, 16 upper girdle, 16
# girdle, 16 lower girdle and 8 pavilion facets) turned at a random angle in 3D and dropped at its own depth; drawn from
# above with a depth buffer: each pixel shows the facet nearest the eye, and its normal is that facet's own (flat)
# plane, so every facet is a small mirror facing its own way and different ones flash as the player or the light
# moves. Gold chips (thin tilted plates) lie among them, gold dust in the gaps; the gaps are dark (deep between them).
# Writes diamond_{albedo,normal,roughness,height,ao}.png and /tmp/diamond_tiled_4x4.png (the tiling check).
import numpy as np
from PIL import Image
N = 2048
rng = np.random.default_rng(250)


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def brilliant():
    """A round brilliant as planes n.x <= d (girdle radius 1, centre at the origin). Proportions near the ideal cut:
    crown 34.5 degrees, table 56%, pavilion 40.8 degrees, a thin girdle."""
    P = []

    def facet(tilt_deg, az, through):  # a plane with its normal tilted from +z, through a given point
        t = np.radians(tilt_deg)
        n = np.array([np.sin(t) * np.cos(az), np.sin(t) * np.sin(az), np.cos(t)])
        P.append((n, float(n @ np.asarray(through))))
    g = 0.02  # half the girdle's height
    crown_h = np.tan(np.radians(34.5)) * (1 - 0.56)
    P.append((np.array([0, 0, 1.0]), g + crown_h))  # table
    for k in range(8):
        a = k * np.pi / 4
        facet(34.5, a, (np.cos(a), np.sin(a), g))  # bezel (kite) facets
        b = a + np.pi / 8
        facet(24.0, b, (0.85 * np.cos(b), 0.85 * np.sin(b), g + crown_h * 0.75))  # star facets
        facet(180 - 40.8, a, (np.cos(a), np.sin(a), -g))  # pavilion mains
    for k in range(16):
        a = k * np.pi / 8 + np.pi / 16
        facet(42.0, a, (np.cos(a), np.sin(a), g))  # upper girdle
        facet(90.0, k * np.pi / 8, (np.cos(k * np.pi / 8), np.sin(k * np.pi / 8), 0))  # girdle
        facet(180 - 42.5, a, (np.cos(a), np.sin(a), -g))  # lower girdle
    return np.array([p[0] for p in P]), np.array([p[1] for p in P])


def chip(r):
    """A gold chip: a thin plate whose outline is the intersection of 5-8 random edges (always convex)."""
    k = r.integers(5, 9)
    ang = np.sort(r.random(k)) * 2 * np.pi
    ns, ds = [np.array([0, 0, 1.0]), np.array([0, 0, -1.0])], [0.08, 0.08]
    for a in ang:
        ns.append(np.array([np.cos(a), np.sin(a), 0.0]))
        ds.append(0.55 + 0.45 * r.random())
    return np.array(ns), np.array(ds)


def rot(r):  # a uniformly random 3D rotation (unit quaternion)
    q = r.normal(size=4)
    q /= np.linalg.norm(q)
    w, x, y, z = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def tilt_rot(r, max_deg):  # a spin about z, then a tilt of at most max_deg toward a random direction
    sp = r.random() * 2 * np.pi
    t = np.radians(max_deg) * r.random()
    az = r.random() * 2 * np.pi
    Rz = np.array([[np.cos(sp), -np.sin(sp), 0], [np.sin(sp), np.cos(sp), 0], [0, 0, 1]])
    k = np.array([-np.sin(az), np.cos(az), 0])  # the tilt axis (in the plane)
    K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    Rt = np.eye(3) + np.sin(t) * K + (1 - np.cos(t)) * K @ K
    return Rt @ Rz


# the depth buffer: top z, the facet's normal, which object, which facet; y in image rows (down)
Z = np.full((N, N), -1e9, np.float32)
NX = np.zeros((N, N), np.float32)
NY = np.zeros((N, N), np.float32)
NZ = np.ones((N, N), np.float32)
OBJ = np.full((N, N), -1, np.int32)
FAC = np.full((N, N), -1, np.int32)
KIND = np.zeros(1 << 16, np.int8)  # per object: 0 diamond, 1 gold chip


def draw(oid, ns, ds, cx, cy, cz, s):
    """Draw a convex object (planes ns.x <= ds, unit size) scaled by s at (cx, cy, cz), wrapping at the edges: each
    pixel's top surface z = min over up-facing planes; inside where that is >= the max over down-facing planes and
    within every sideways plane."""
    up = ns[:, 2] > 1e-4
    dn = ns[:, 2] < -1e-4
    side = ~(up | dn)
    R = int(np.ceil(s * 1.05)) + 1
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
            win = inside & (zw > Z[sl])
            if not win.any():
                continue
            Z[sl][win] = zw[win]
            NX[sl][win] = ns[which, 0][win]
            NY[sl][win] = ns[which, 1][win]
            NZ[sl][win] = ns[which, 2][win]
            OBJ[sl][win] = oid
            FAC[sl][win] = which[win]


bn, bd = brilliant()
oid = 0
# the diamonds: radius 9-26 px (most small), enough to cover the bed several deep (9000 left a third bare, 26000 dark gaps that read grey from afar)
for i in range(36000):
    s = 9 * (26 / 9) ** (rng.random() ** 1.6)
    R = rot(rng)
    draw(oid, bn @ R.T, bd, rng.random() * N, rng.random() * N, rng.random() * 30, s)
    KIND[oid] = 0
    oid += 1
# gold chips among them: thin plates tilted up to 60 degrees (so their gold shows), most near the top of the bed
for i in range(1400):
    s = 3.5 + 9 * rng.random() ** 2
    ns, ds = chip(rng)
    R = tilt_rot(rng, 60)
    draw(oid, ns @ R.T, ds, rng.random() * N, rng.random() * N, 18 + rng.random() * 22, s)
    KIND[oid] = 1
    oid += 1
print('objects', oid, 'uncovered', int((OBJ < 0).sum()))

# ---- colour ----
gap = OBJ < 0
is_gold = (~gap) & (KIND[np.maximum(OBJ, 0)] == 1)
is_gem = (~gap) & ~is_gold
# each facet of each diamond its own shade: a diamond's facets show what they mirror (mostly bright white, some steel
# grey, a few dark); the reflections in game add on top
key = (OBJ.astype(np.int64) * 131 + FAC * 7919) % 1000003
h1 = ((key * 2654435761) % 4294967296) / 4294967296.0
h2 = ((key * 40503 + 12345) % 65536) / 65536.0
shade = np.where(h1 < 0.12, 0.30 + 0.25 * h2, np.where(h1 < 0.40, 0.62 + 0.2 * h2, 0.86 + 0.14 * h2)).astype(np.float32)
c = col('#f4f8ff')[None, None, :] * shade[..., None]
c = c * 0.94 + col('#c9d7ea')[None, None, :] * 0.06  # a cool cast
# fire: on some facets a hint of spectral colour
fire = (h2 > 0.93) & (h1 > 0.4)
hue = ((key * 97) % 360) / 360.0
spec = np.dstack([0.5 + 0.5 * np.cos(2 * np.pi * (hue + k / 3)) for k in range(3)]).astype(np.float32)
c = np.where((fire & is_gem)[..., None], c * 0.78 + spec * 0.22 * shade[..., None], c)  # (a hint, not candy)
# gold chips: brighter where a chip faces up
gtone = np.clip(NZ * 0.7 + 0.3 * h2, 0, 1)
gold = col('#7a5418')[None, None, :] * (1 - gtone[..., None]) + col('#e8b850')[None, None, :] * gtone[..., None]
gold = np.where((gtone > 0.85)[..., None], gold * 0.6 + col('#ffe7a8') * 0.4, gold)
c = np.where(is_gold[..., None], gold, c)
# the gaps: deep and dark between the stones, gold dust in some
c = np.where(gap[..., None], col("#3b3f47")[None, None, :], c)
dust = gap & (rng.random((N, N)) < 0.03)
c = np.where(dust[..., None], col('#b08a3a')[None, None, :], c)
# facet edges: a thin bright line where one facet meets another (polish catches there)
edge = np.zeros((N, N), bool)
for dx, dy in ((1, 0), (0, 1)):
    o = np.roll(OBJ, (-dy, -dx), (0, 1))
    f = np.roll(FAC, (-dy, -dx), (0, 1))
    edge |= (o == OBJ) & (f != FAC) & is_gem
c = np.where(edge[..., None], c * 0.75 + 0.25, c)

# ---- height, normal, roughness, ao ----
zv = np.where(gap, np.nan, Z)
lo, hi = np.nanpercentile(zv, 1), np.nanpercentile(zv, 99.5)
# kept to 0.3-0.7 (the gaps 0.3): the facets' tilt is in the normal map; the height map is what the game blends
# and shades depth with, and a full 0..1 of sharp steps could make the surface swim
h = np.where(gap, 0.3, 0.38 + 0.32 * np.clip((Z - lo) / (hi - lo), 0, 1)).astype(np.float32)
nz = np.maximum(NZ, 0.05)  # (a facet seen from above faces up; the clamp only guards edge pixels)
ln = np.sqrt(NX * NX + NY * NY + nz * nz)
nx = np.where(gap, 0, NX / ln)
ny = np.where(gap, 0, NY / ln)
nz = np.where(gap, 1, nz / ln)
# (0.03 made each facet so exact a mirror that only ~60 facets of the whole texture caught one light; 0.09 ~ several
# hundred, each still a sharp flash)
rough = np.where(is_gem, 0.09, np.where(is_gold, 0.16, 0.6)).astype(np.float32)
hn = np.clip((Z - lo) / (hi - lo), 0, 1)
ao = np.where(gap, 0.25, np.clip(1 - 0.55 * (1 - hn) ** 2, 0, 1)).astype(np.float32)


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
