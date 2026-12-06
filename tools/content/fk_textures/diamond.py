# (2026-12-05) The Diamond Block's textures, made by FlameKit (not game art): seamless (tileable) 4096 px.
# Owner: "a sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond"; then a flat
# slab with gold (14:56), a glitter slab (15:08), a bed of small cut diamonds with gold (15:28), clean clear crystals
# (15:44 "no gold flake or other dark artifacts"; 15:58 "smaller, finer"), a natural pile of identical cut diamonds
# (16:08-16:10), an outcrop of crystals with depth (16:22 "a natural outcropping of diamonds", 16:27 "the surface needs
# to have depth and dimension to it as well, it cannot be flat"); 16:39 "anyway to make it higher resolution?"; 16:45
# "player did not like it... they want it to look more like gems... with depth and dimension, not flat".
# So: a natural pile of cut gems: identical round brilliants (table, 8 bezel, 8 star, 16 upper girdle, 16 girdle, 16
# lower girdle, 8 pavilion facets, as real convex 3D stones), most lying roughly face up, some tipped, overlapping;
# drawn from above with a depth buffer. What makes a cut stone read as a gem: through its table and crown you see its
# pavilion facets below (the kaleidoscope), so each pixel knows both the facet on top and the pavilion facet under it
# and mixes the two. Depth: every facet's full tilt in the normal map, the full height range (stones on top of the pile
# highest), shade in the hollows, deeper stones cooler. All bright (no gold, nothing dark): white, icy blue, blue-grey.
# 17:01 "it looks good, any way to add a bright glow to it? light it up?": a glow map (emissive; the block is drawn like
# the Red Luminescent Block, 175, which has one): the stones glow icy white from within in their own facet pattern,
# brightest through the tables and along the facets, dimmer on deeper stones and in the gaps (so the cut still shows,
# not a white blob).
# 17:18 "can it still have a high glossy glass like finish too": a reflectance map of its own (drawn like the Red
# Luminescent Block it had that glowing dirt's): diamond reflects about 17% straight on (its refractive index 2.42),
# glass and stone about 4%, so full reflectance (1.0 = 16% in the usual PBR scale), and the surface smoother (0.02).
# Writes diamond_{albedo,normal,roughness,height,ao,emissive,reflectance}.png and /tmp/diamond_tiled_4x4.png.
import numpy as np
from PIL import Image
N = 4096  # (16:39 owner "higher resolution": was 2048)
SC = N / 2048  # sizes and distances below are in 2048-px units times SC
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


def tilt_rot(r, max_deg):  # a spin about z, then a tilt of at most max_deg toward a random direction
    sp = r.random() * 2 * np.pi
    t = np.radians(max_deg) * r.random()
    az = r.random() * 2 * np.pi
    Rz = np.array([[np.cos(sp), -np.sin(sp), 0], [np.sin(sp), np.cos(sp), 0], [0, 0, 1]])
    k = np.array([-np.sin(az), np.cos(az), 0])  # the tilt axis (in the plane)
    K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
    return (np.eye(3) + np.sin(t) * K + (1 - np.cos(t)) * K @ K) @ Rz


# the depth buffer: per pixel the top surface's z, its facet's normal, the stone, the facet on top and the facet
# under it (the bottom of the same stone at that pixel: what is seen through the top); the stone behind (outlines)
Z1 = np.full((N, N), -1e9, np.float32)
N1 = np.zeros((N, N, 3), np.float32)
O1 = np.full((N, N), -1, np.int32)
F1 = np.full((N, N), -1, np.int16)
B1 = np.full((N, N), -1, np.int16)
O2 = np.full((N, N), -1, np.int32)


def draw(oid, ns, ds, cx, cy, cz, s):
    """Draw a convex stone (planes ns.x <= ds, unit size) scaled by s at (cx, cy, cz), wrapping at the edges: its top
    z = min over up-facing planes, its bottom = max over down-facing ones; inside where top >= bottom and within every
    sideways plane."""
    up = ns[:, 2] > 1e-4
    dn = ns[:, 2] < -1e-4
    side = ~(up | dn)
    iu, idn = np.flatnonzero(up), np.flatnonzero(dn)
    R = int(np.ceil(s * 1.15)) + 1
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
            zb = (ds[dn, None, None] - ns[dn, 0, None, None] * u - ns[dn, 1, None, None] * v) / ns[dn, 2, None, None]
            top, bot = zt.min(0), zb.max(0)
            inside = top >= bot
            if side.any():
                inside &= ((ns[side, 0, None, None] * u + ns[side, 1, None, None] * v) <= ds[side, None, None]).all(0)
            zw = (cz + top * s).astype(np.float32)
            sl = (slice(ya, yb), slice(xa, xb))
            front = inside & (zw > Z1[sl])
            if not front.any():
                continue
            O2[sl] = np.where(front, O1[sl], O2[sl])
            Z1[sl] = np.where(front, zw, Z1[sl])
            O1[sl] = np.where(front, oid, O1[sl])
            ft = iu[zt.argmin(0)]
            F1[sl] = np.where(front, ft, F1[sl])
            B1[sl] = np.where(front, idn[zb.argmax(0)], B1[sl])
            N1[sl] = np.where(front[..., None], ns[ft], N1[sl])


bn, bd = brilliant()
GEM = 84 * SC  # every stone the same size (girdle radius; 17:13 owner "slightly larger so they stand out": was 46;
# 2026-12-06 10:47 the players "could they have the diamonds bigger so they stand out more": was 58)
oid = 0


def one(x, y):
    global oid
    R = tilt_rot(rng, 35 if rng.random() < 0.8 else 75)  # most lie roughly face up (their crown and table show)
    draw(oid, bn @ R.T, bd, x, y, rng.random() * 40 * SC, GEM)
    oid += 1


for i in range(330):  # (fewer as they are bigger: 700 at 58; the bare places are filled below either way)
    one(rng.random() * N, rng.random() * N)
while (O1 < 0).any() and oid < 20000:  # then on whatever is still bare until nothing is
    ys, xs = np.nonzero(O1 < 0)
    j = rng.integers(len(ys))
    one(xs[j] + rng.normal() * 8 * SC, ys[j] + rng.normal() * 8 * SC)
# (2026-12-06 10:50 owner "make some of the diamonds stand out more so more of the diamond shape is exposed") Featured
# stones on top of the finished pile: higher than any other (their whole outline, crown and table show, the hollow round
# them deeper), face up (tilted 15 degrees at most), 12% larger; about one in each cell of a 4 x 4 grid over the tile
# (spread, never clumped; 3 cells in 4 get one).
FEAT_GRID, FEAT_SIZE = 4, 1.12
feat, FEAT0 = 0, oid  # FEAT0: the first featured stone's id
for gi in range(FEAT_GRID):
    for gj in range(FEAT_GRID):
        if rng.random() < 0.25:
            continue
        x = (gi + 0.2 + 0.6 * rng.random()) * N / FEAT_GRID
        y = (gj + 0.2 + 0.6 * rng.random()) * N / FEAT_GRID
        draw(oid, bn @ tilt_rot(rng, 15).T, bd, x, y, (55 + 10 * rng.random()) * SC, GEM * FEAT_SIZE)
        oid += 1
        feat += 1
print('gems', oid, 'featured', feat)

# ---- colour: the facet on top mixed with the pavilion facet seen through it ----
nrm = N1 / np.linalg.norm(N1, axis=2, keepdims=True)
light = np.array([-0.35, -0.45, 0.82], np.float32)
light /= np.linalg.norm(light)
facing = np.clip((nrm * light).sum(2), -1, 1)
top_tone = (0.75 + 0.25 * facing).astype(np.float32)  # the crown facets by their direction
# the pavilion facets: alternating bright and icy (a cut stone's light and shade inside), each stone its own turn
bk = (B1.astype(np.int64) * 7 + O1.astype(np.int64) * 3) % 5
# (strong enough to read as a gem's brilliance; the lowest is icy blue-grey, not dark)
pav = np.choose(np.clip(bk, 0, 4), [np.float32(1.0), np.float32(0.6), np.float32(0.9), np.float32(0.52), np.float32(0.8)])
is_table = F1 == 0
see = np.where(is_table, 0.72, 0.45).astype(np.float32)  # more is seen through the table than through the crown
tone = top_tone * (1 - see) + pav * see
cool = np.clip(0.2 + 0.9 * (1 - tone), 0, 1)[..., None]
c = (col('#ffffff')[None, None, :] * (1 - cool) + col('#bcd3ee')[None, None, :] * cool) * (0.55 + 0.45 * tone[..., None])
c = c.astype(np.float32)
del bk, pav, see, cool


def edges(a):  # where a value changes to the right or below
    return (np.roll(a, -1, 1) != a) | (np.roll(a, -1, 0) != a)


def soften(e, passes):  # widen a line into a soft one (wrapping)
    a = e.astype(np.float32)
    for _ in range(passes):
        a = (a * 2 + np.roll(a, 1, 0) + np.roll(a, -1, 0) + np.roll(a, 1, 1) + np.roll(a, -1, 1)) / 6
    return a


same = ~edges(O1)
# the pavilion's facet lines seen through the top: fine and soft, icy blue
pl = soften(edges(B1) & same, int(SC * SC))
c = c * (1 - 0.35 * pl[..., None]) + col('#9fb8d6') * 0.35 * pl[..., None]
# the crown's facet edges: a faint soft highlight (17:13 owner "the white lines on the edges stand out too much": they
# were a crisp white line)
fe = edges(F1) & same
fs = soften(fe, int(SC * SC))
c = c * (1 - 0.18 * fs[..., None]) + 0.18 * fs[..., None]
# each stone's outline: soft icy blue
so = soften(~same, int(SC * SC))
c = c * (1 - 0.5 * so[..., None]) + col('#a3b9d3') * 0.5 * so[..., None]
# a faint fire on some crown facets (a hint of spectral colour)
key = (O1.astype(np.int64) * 131 + F1.astype(np.int64) * 7919) % 1000003
fire = (((key * 97) % 100) < 5) & ~is_table  # only on some small crown facets (whole tables in colour looked like plastic)
hue = ((key * 37) % 100) / 100.0
spec = np.dstack([0.5 + 0.5 * np.cos(2 * np.pi * (hue + k / 3)) for k in range(3)]).astype(np.float32)
c = np.where(fire[..., None], c * 0.85 + (0.5 * spec + 0.5) * 0.15, c)
del key, fire, hue, spec

# ---- depth (16:27 / 16:45: not flat) ----
lo, hi = np.percentile(Z1, 1), np.percentile(Z1, 99.5)
hn = np.clip((Z1 - lo) / (hi - lo), 0, 1).astype(np.float32)
c = c * (1 - 0.28 * (1 - hn[..., None])) + col('#b2c7df') * 0.28 * (1 - hn[..., None])  # deeper stones cooler
# (10:50) the featured stones' shadow on the pile below them, away from the light (down and right): their whole round
# outline stands out; icy blue-grey like the outlines, never dark (15:44)
featm = (O1 >= FEAT0).astype(np.float32)
cast = np.roll(featm, (int(7 * SC), int(6 * SC)), axis=(0, 1))  # the stone's shape moved away from the light
shadow = (np.clip(soften(cast > 0.5, 6 * int(SC * SC)) * 1.3, 0, 1) * (1 - featm)).astype(np.float32)  # soft-edged
c = c * (1 - 0.5 * shadow[..., None]) + col('#9fb3cc') * 0.5 * shadow[..., None]
c = np.clip(c, 0.5, 1)  # (15:44 "no ... dark artifacts": the lowest is pale blue-grey)


def blur(a, sg):  # periodic gaussian blur (tiles)
    f = (np.fft.fftfreq(N)[:, None] ** 2 + np.fft.fftfreq(N)[None, :] ** 2).astype(np.float32)
    return np.fft.irfft2(np.fft.rfft2(a) * np.exp(-2 * np.pi ** 2 * sg * sg * f[:, :N // 2 + 1]), s=a.shape).astype(np.float32)


hollow = np.clip((blur(hn, 12 * SC) - hn) * 4, 0, 1)
ao = np.clip((0.62 + 0.38 * hn ** 0.7) * (1 - 0.35 * hollow), 0.45, 1).astype(np.float32)
nx, ny, nz = nrm[..., 0], nrm[..., 1], np.maximum(nrm[..., 2], 0.08)
ln = np.sqrt(nx * nx + ny * ny + nz * nz)
nx, ny, nz = nx / ln, ny / ln, nz / ln
rough = np.full((N, N), 0.02, np.float32)  # (17:18: was 0.05)


# ---- the glow (17:01) ----
lum = c.mean(2)
glow = np.clip((lum - 0.5) / 0.5, 0, 1) ** 1.2 * (0.45 + 0.55 * hn)  # the brighter facets glow, the deeper stones less
glow = np.clip(glow + 0.08 * fs * hn, 0, 1)  # the crown's facet edges a little brighter (was 0.35 on a hard line)
glow = glow * (1 - 0.4 * shadow)  # (10:50) dimmer in the featured stones' shadow
emis = (glow[..., None] * (col('#dcebff') * 0.75 + c * 0.25)).astype(np.float32)
del lum, glow


def save(a, name, mode):
    Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), mode).save(f'diamond_{name}.png')


save(c * 255, 'albedo', 'RGB')
save(np.dstack([(nx + 1) * 127.5, (ny + 1) * 127.5, (nz + 1) * 127.5]), 'normal', 'RGB')
save(rough * 255, 'roughness', 'L')
save(hn * 255, 'height', 'L')
save(ao * 255, 'ao', 'L')
save(emis * 255, 'emissive', 'RGB')
# one value over the whole face: 512 px is enough (the game draws each map at its own size)
Image.fromarray(np.full((512, 512), 255, np.uint8), 'L').save('diamond_reflectance.png')
img = Image.open('diamond_albedo.png').resize((2048, 2048), Image.LANCZOS)  # (the check at 2048: memory)
tile = Image.new('RGB', (4 * 2048, 4 * 2048))
for i in range(4):
    for j in range(4):
        tile.paste(img, (i * 2048, j * 2048))
tile.resize((2048, 2048), Image.LANCZOS).save('/tmp/diamond_tiled_4x4.png')
print('ok')
