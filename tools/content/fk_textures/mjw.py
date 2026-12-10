# (2026-12-05, owner 17:50 "create a new block styled after the Ornamental Wallpaper ... called Marijuana Wallpaper and
# use the leaf pattern ... for the wall paper the floor piece and the ceiling pieces will be made of a decorative wood
# grained plank. the border edges could have a wood or stone trim around the outside border"; 17:53 on the first
# leaves "I like the colors, but make it look more like a pot leaf"; 17:54 "looks better") The Marijuana Wallpaper's
# textures, made by FlameKit (not game art, not the stock image the owner showed): seamless (tileable) 2048 px, one set
# per part of the block as the game draws it (custom_blocks.cpp OwnMaterial sets; the edge band is the wall too, and the
# wood trim is the game's own edge objects, grown: custom_blocks.cpp kOwnDeco):
#   mjw_wall    the walls (and the variation set): pot leaves in four greens on dark green, printed on paper
#   mjw_floor   the floors: chevron parquet, warm brown wood
#   mjw_ceiling the ceilings: beaded wood planks
# Each: _albedo, _normal, _roughness, _height, _ao; the wall also _emissive and _metallic (the gold leaves). Also
# /tmp/mjw_preview_*.png (the looks), /tmp/mjw_tiled.png and /tmp/mjw_gold_lit.png (the wall lit, to see the gold).
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage
N = 2048
rng = np.random.default_rng(249)


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def blur(a, s):  # periodic gaussian blur (tiles)
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], s) for i in range(a.shape[2])])
    f = np.fft.fftfreq(N)[:, None] ** 2 + np.fft.fftfreq(N)[None, :] ** 2
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * s * s * f)).real.astype(np.float32)


def aniso(seed, along, across, angle=0.0):
    """Tileable noise stretched along a direction (wood grain): its spectrum kept narrow along `angle` (radians from +x).
    along / across: feature sizes in px."""
    r = np.random.default_rng(seed)
    fy = np.fft.fftfreq(N)[:, None]
    fx = np.fft.fftfreq(N)[None, :]
    u = fx * np.cos(angle) + fy * np.sin(angle)  # frequency along the grain
    v = -fx * np.sin(angle) + fy * np.cos(angle)  # across it
    spec = np.exp(-(u * along) ** 2) * np.exp(-(v * across) ** 2 * 0.15) * (np.abs(v) * N > 1)
    z = np.fft.ifft2(np.fft.fft2(r.normal(size=(N, N))) * spec).real
    return ((z - z.min()) / (z.max() - z.min())).astype(np.float32)


def grain_of(seed, angle):
    """Wood grain along `angle`: fine streaks, broad figure bands, both wavy (warped across the grain), and dark lines.
    Returns (grain 0..1, lines 0..1), tileable."""
    base = aniso(seed, 320, 4, angle)
    fig = aniso(seed + 1, 900, 70, angle)
    fine = aniso(seed + 3, 520, 1.4, angle)
    w = (aniso(seed + 2, 260, 260, 0.0) - 0.5) * 60  # how far each place is pushed across the grain
    ox, oy = -np.sin(angle) * w, np.cos(angle) * w
    def warp(a):
        return ndimage.map_coordinates(a, [(yy + oy) % N, (xx + ox) % N], order=1, mode='grid-wrap').astype(np.float32)
    g = 0.55 * warp(base) + 0.45 * warp(fig)
    lines = np.clip((warp(fine) - 0.6) * 5, 0, 1)
    return (g - g.min()) / (g.max() - g.min()), lines


def normal_from(h, strength):
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    nz = 1 / np.sqrt(gx * gx + gy * gy + 1)
    return np.dstack([(-gx * nz + 1) * 127.5, (-gy * nz + 1) * 127.5, (nz + 1) * 127.5])


def ao_from(h, s=6, k=3.0):
    return np.clip(1 - np.clip((blur(h, s) - h) * k, 0, 1) * 0.6, 0.35, 1)


# (owner 18:33 "the edges around the wall paper need distinct firm wood edges like wood trim would have. the leave
# should not fade into the wood trim") The game chooses between the wall set and the edge set by their heights as well
# as by the distance from the edge: the game's own wallpaper has the SAME flat height (0.38) in both (measured: p5 0.36,
# p95 0.42), so its edge band begins at a firm line. The wall here likewise (it is its own edge band now): FLAT_H, its
# relief only in the normal map.
FLAT_H = 0.38


def save(prefix, alb, h, strength, rough, ao, flat=False):
    Image.fromarray(np.clip(alb * 255, 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_albedo.png')
    Image.fromarray(np.clip(normal_from(h, strength), 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_normal.png')
    Image.fromarray(np.clip(rough * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_roughness.png')
    hs = np.full_like(h, FLAT_H) if flat else h
    Image.fromarray(np.clip(np.round(hs * 255), 0, 255).astype(np.uint8), 'L').save(f'{prefix}_height.png')
    Image.fromarray(np.clip(ao * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_ao.png')


def wood_colour(grain, tone, base='#6e3f28', light='#9a5f3c', dark='#3a2014'):
    """grain 0..1 (rings/streaks), tone per plank (-1..1): reddish brown wood like the owner's screenshot."""
    t = np.clip(0.5 + 0.55 * (grain - 0.5) + 0.18 * tone, 0, 1)[..., None]
    c = col(dark) * (1 - t) + col(light) * t
    return c * 0.55 + col(base) * 0.45 * (0.85 + 0.3 * t)


yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)

# ================= the walls: pot leaves on paper =================
S = 2 * N
img = Image.new('RGB', (S, S), (20, 38, 26))
msk = Image.new('L', (S, S), 0)
d, dm = ImageDraw.Draw(img), ImageDraw.Draw(msk)
# (2026-12-10 07:52 owner: "the green leaves in the background look a washed out when light is reflected off of it")
# deeper, more saturated greens (were (52, 92, 58), (70, 128, 66), (96, 160, 78), (150, 196, 120): grey-green and pale)
greens = [(30, 92, 42), (40, 128, 48), (58, 164, 56), (104, 204, 78)]


def leaflet(L, W):
    """A pot-leaf leaflet along +x: narrow at its base, widest near 40%, a long point; saw teeth leaning to the tip."""
    def width(t):
        t = min(max(t, 0.0), 1.0)
        return W * (np.sin(np.pi / 2 * t / 0.4) ** 0.8 if t < 0.4 else np.cos(np.pi / 2 * (t - 0.4) / 0.6) ** 1.1)
    nt = 24
    up = [(0.0, 0.0)]
    for k in range(nt):
        t0 = 0.04 + 0.94 * k / nt
        t1 = 0.04 + 0.94 * (k + 1) / nt
        tip = t0 + 0.85 * (t1 - t0)
        up.append((L * t0, width(t0) * 0.82))
        up.append((L * tip, width(tip) * 1.12 + 0.004 * L))
    up.append((L, 0.0))
    dn = [(x, -y) for x, y in up[::-1]]
    return np.array(up + dn[1:])


def leaf(cx, cy, size, rot, colr, vein=None, also=()):
    """One pot leaf at cx, cy (wrapped round the tile). also: further (draw, fill) pairs the leaf is drawn into too (the
    gold leaves' own mask)."""
    vein = vein or tuple(min(255, int(c * 1.35)) for c in colr)
    spread = [0, 0.52, -0.52, 1.05, -1.05, 1.85, -1.85]  # a long centre leaflet, pairs falling off, the last pair down
    lens = [1.0, 0.84, 0.84, 0.6, 0.6, 0.3, 0.3]
    for a, l in sorted(zip(spread, lens), key=lambda z: z[1]):
        P = leaflet(size * l, size * l * 0.1)
        ang = rot + a - np.pi / 2
        R = np.array([[np.cos(ang), -np.sin(ang)], [np.sin(ang), np.cos(ang)]])
        Q = P @ R.T
        for ox in (-S, 0, S):
            for oy in (-S, 0, S):
                pts = [(cx + x + ox, cy + y + oy) for x, y in Q]
                xs = [p[0] for p in pts]
                ys = [p[1] for p in pts]
                if max(xs) < 0 or min(xs) > S or max(ys) < 0 or min(ys) > S:
                    continue
                d.polygon(pts, fill=colr)
                dm.polygon(pts, fill=255)
                for dd, ff in also:
                    dd.polygon(pts, fill=ff)
                e = (cx + ox + np.cos(ang) * size * l * 0.85, cy + oy + np.sin(ang) * size * l * 0.85)
                d.line([(cx + ox, cy + oy), e], fill=vein, width=max(2, int(size * 0.008)))
    for ox in (-S, 0, S):
        for oy in (-S, 0, S):
            sx, sy = cx + ox, cy + oy
            ex, ey = sx + np.cos(rot + np.pi / 2) * size * 0.28, sy + np.sin(rot + np.pi / 2) * size * 0.28
            d.line([(sx, sy), (ex, ey)], fill=vein, width=max(3, int(size * 0.02)))
            dm.line([(sx, sy), (ex, ey)], fill=255, width=max(3, int(size * 0.02)))
            for dd, ff in also:
                dd.line([(sx, sy), (ex, ey)], fill=ff, width=max(3, int(size * 0.02)))


lr = np.random.default_rng(7)
# (19:09 owner "make the leaves more dense together? so there is less dead space on the pattern") two layers on
# jittered grids: 18 x 18 underneath (darker), 15 x 15 on top (brighter), shuffled; was one 12 x 12
for G, lo, hi, sz in ((18, 0.45, 0.7, 330), (15, 0.7, 1.0, 360)):
    cells = [(i, j) for i in range(G) for j in range(G)]
    lr.shuffle(cells)
    for n, (i, j) in enumerate(cells):
        colr = greens[min(3, int(lr.random() * 4))]
        colr = tuple(int(c * (lo + (hi - lo) * n / len(cells))) for c in colr)
        leaf((i + 0.5 + 0.8 * (lr.random() - 0.5)) * S / G, (j + 0.5 + 0.8 * (lr.random() - 0.5)) * S / G, sz + 170 * lr.random(),
             lr.random() * 2 * np.pi, colr)
# (2026-12-06, owner 10:21 "the players would like to add a metallic gold metal colored pot leaf randomly added into the
# collage of leaves ... it should look like a gold flake shaped as a pot leaf") GOLD_N gold-leaf pot leaves on top, at
# random places and turns (their own random numbers: the green leaves stay as they were), the size of the top layer's:
# metallic (mjw_wall_metallic) and glossy; the weave does not show through the gold. (10:38 owner "can you make it more of
# a solid gold shiny metallic color?") Solid polished gold: one rich gold, a gentle wave in its surface (the normal map)
# for the highlights to roll over, no veins; no crumpled mottling (10:2x's first look). Each gold leaf is
# domed like a stamped metal leaf (its leaflets rounded across): the light runs along their middles and falls off at
# their edges - the bright-and-deep contrast that reads as polished metal (a flat one read as yellow paint).
# Spread: one in each cell of a GOLD_GRID x GOLD_GRID grid over the tile, anywhere in its cell (random, never clumped).
GOLD_GRID = 3
gmsk = Image.new('L', (S, S), 0)
dg = ImageDraw.Draw(gmsk)
gr = np.random.default_rng(2491)
for gi in range(GOLD_GRID):
    for gj in range(GOLD_GRID):
        leaf((gi + 0.15 + 0.7 * gr.random()) * S / GOLD_GRID, (gj + 0.15 + 0.7 * gr.random()) * S / GOLD_GRID, 380 + 150 * gr.random(),
             gr.random() * 2 * np.pi, (190, 140, 46), vein=(190, 140, 46), also=((dg, 255),))  # no veins on the gold (Dec 8 10:02)
wall = np.asarray(img.resize((N, N), Image.LANCZOS), np.float32) / 255
leafm = np.asarray(msk.resize((N, N), Image.LANCZOS), np.float32) / 255
goldm = np.asarray(gmsk.resize((N, N), Image.LANCZOS), np.float32) / 255
# the gold's surface: a gentle, wide wave (0..1), no crumples
wave = blur(rng.normal(size=(N, N)).astype(np.float32), 22)
wave = (wave - wave.min()) / (wave.max() - wave.min())
paper = blur(rng.normal(size=(N, N)).astype(np.float32), 0.8)
paper = (paper - paper.min()) / (paper.max() - paper.min())
# (19:09 owner "Give it a bit of texture as well so it looks more like wallpaper or cloth") a fine linen weave: threads
# across and down (8 px apart, 256 per tile: it tiles), each thread's thickness wandering, over and under
TP = 8.0
wx_ = np.sin(2 * np.pi * xx / TP)
wy_ = np.sin(2 * np.pi * yy / TP)
slub_x = blur(rng.normal(size=(N, N)).astype(np.float32), 3)[:, :1] * np.ones((1, N), np.float32)  # per row (weft)
slub_y = blur(rng.normal(size=(N, N)).astype(np.float32), 3)[:1, :] * np.ones((N, 1), np.float32)  # per column (warp)
slub_x = (slub_x - slub_x.mean()) / (slub_x.std() + 1e-6)
slub_y = (slub_y - slub_y.mean()) / (slub_y.std() + 1e-6)
over = np.sign(np.sin(np.pi * (np.floor(xx / TP) + np.floor(yy / TP))))  # plain weave: which thread is on top
weave = 0.5 + 0.25 * (wy_ * (1 + 0.25 * slub_x)) * (over > 0) + 0.25 * (wx_ * (1 + 0.25 * slub_y)) * (over <= 0)
weave = blur(weave.astype(np.float32), 0.7)
cloth = wall * (0.86 + 0.2 * weave[..., None]) * (0.97 + 0.05 * paper[..., None])
# solid gold (a metal's albedo is its reflection colour: rich yellow gold), no veins
# (2026-12-08 09:44 owner, with a screenshot: "the gold leafs ... look flat to me. they need to look bright and metallic")
# In the game the gold read as flat khaki: a metal mirrors its room (here dim and green), and the even glow flattened
# what was left. So the shine is part of the leaf now: each leaf DOMED (rising gently from its edge, smooth across, no
# veins), lit from the upper left into the colour itself - near-white gold where the dome faces the light, rich gold
# on the flat, deep amber where it faces away - and the glow on the highlights only (they sparkle in a dark room).
# (2026-12-10 07:52 owner, with a screenshot: "anyway to get rid of this hexagon pattern in the middle of the leaf?") The
# dome was the distance to the leaf's edge, whose ridges (where the leaflets meet, the distance's medial lines) showed as
# a hexagon. Now a soft blur of the leaf's shape, eased (smoothstep): rounded edges, a flat middle, nothing sharp anywhere.
dome = np.clip(blur(goldm, 7.0) / 0.92, 0, 1)
emboss = dome * dome * (3 - 2 * dome)  # smooth: no veins (Dec 8 10:02 owner "can you hide the veins of the leaf?")
broad = np.clip(blur(goldm, 22.0) / 0.8, 0, 1)  # and the whole leaf gently curved (a wide blur: no ridges either)
# (12-10 08:32 owner "the bevel edge around the leaf is too distinct.. maybe just make it a bit flat") the edge's roll
# 0.65 -> 0.2 and softer (blur 5 -> 7), the light 7 -> 4.5: a nearly flat leaf, its broad curve left
emboss = 0.2 * emboss + 0.6 * broad * broad * (3 - 2 * broad)  # not cut off at the leaf's edge (x goldm made a step: a rim)
gy_, gx_ = np.gradient(emboss)
en = np.dstack([-gx_ * 4.5, -gy_ * 4.5, np.ones_like(emboss)])
en /= np.linalg.norm(en, axis=2, keepdims=True)
EL = np.array([-0.55, -0.55, 0.63]); EL /= np.linalg.norm(EL)  # the baked light: upper left (image y down)
EH = EL + np.array([0, 0, 1.0]); EH /= np.linalg.norm(EH)
lit_d = np.clip((en * EL).sum(2), 0, 1)
lit_s = np.clip((en * EH).sum(2), 0, 1) ** 24
lit_s = np.maximum(lit_s, 0.15 * np.clip((en * EH).sum(2), 0, 1) ** 6)  # the sharp glint and a softer sheen round it
GOLD_DEEP, GOLD, GOLD_HI = col('#9a5c0a'), col('#ffc62e'), col('#fff6c4')
t_ = np.clip((lit_d - 0.45) / 0.3, 0, 1)[..., None]  # the flat (0.63) full gold; only edges facing away go amber
foil = GOLD_DEEP + (GOLD - GOLD_DEEP) * t_  # deep amber facing away -> rich gold on the flat
foil = foil + (GOLD_HI - foil) * np.clip(lit_s * 1.6, 0, 1)[..., None]  # near-white gold on the glints
foil = foil * (0.9 + 0.1 * wave[..., None])
G = goldm[..., None]
wall = cloth * (1 - G) + np.clip(foil, 0, 1) * G
h = 0.5 + 0.06 * blur(leafm, 1.2) + 0.05 * (weave - 0.5) * (1 - goldm) + 0.02 * (paper - 0.5)  # the print a little raised, the weave
gsoft = blur(goldm, 3.0)  # (12-10 08:32) the gold's rise eased at its edge: a hard step drew a distinct bevel in the game's light
h = h + gsoft * (0.03 + 0.03 * (wave - 0.5)) + 0.12 * emboss * gsoft  # the gold raised and gently curved
rough = 0.9 * (1 - goldm) + 0.12 * goldm  # matte cloth and leaves (12-10: the leaves were glossier, 0.68: a white sheen); the gold polished
save('mjw_wall', wall, h, 6.0, rough, np.ones((N, N), np.float32), flat=True)
Image.fromarray(np.clip(blur(goldm, 0.6) * 255, 0, 255).astype(np.uint8), 'L').save('mjw_wall_metallic.png')
# (19:11 owner "maybe give it a light gentle green backlit glow to it?") a glow map: soft green light from behind the
# paper, strongest in the gaps between the leaves and round their edges, fainter through the leaves (as light shines
# through a leaf); the weave dims it a little between the threads. FlameKit adds the glow slot (kOwnGlow, strength 1).
back = blur(1 - leafm, 5)
# the leaves pass their own colour (brightened) so the pattern still reads in the dark: not black cut-outs
# (2026-12-10 07:52 owner: "its it possible to change the light the block emits to a more golden color?") the light behind
# the paper is warm gold now (#ffd25c at 0.55; was green #5cff8a at 0.38: a dimmer gold read as brown); the leaves pass a little less of their own green (0.32 -> 0.22), so
# they stay deep green instead of a light glowing green
emis = col('#ffd25c')[None, None, :] * (0.55 * back)[..., None] + np.clip(wall * 1.25, 0, 1) * (0.22 * leafm)[..., None]
emis = emis * (0.88 + 0.12 * weave[..., None])
# no green light through the gold; (10:38 "solid gold shiny") its own warm gold glow: polished metal mirrors the room and
# goes dark bronze in a dim one, so the gold glows a little itself and stays bright gold in any light; the metal's own
# highlights and reflections come on top
# the gold's own light: a little on the whole leaf, most on its glints (12-08: was 0.6 x the whole leaf, which flattened it)
emis = emis * (1 - G) + (np.clip(foil, 0, 1) * 0.30 + GOLD_HI * np.clip(lit_s * 1.4, 0, 1)[..., None] * 0.55) * G  # bright in a dim room; the baked shading keeps its relief
Image.fromarray(np.clip(emis * 255, 0, 255).astype(np.uint8), 'RGB').save('mjw_wall_emissive.png')

# ================= the floor: chevron parquet =================
C = N / 8  # column width: 8 columns (4 chevron pairs) across
P = N / 24  # plank pitch down a column
col_i = np.floor(xx / C).astype(np.int32)
xl = xx - col_i * C
s = np.where(col_i % 2 == 0, 1.0, -1.0)
v = yy - s * xl  # along the column, sheared: plank boundaries are v = k * P
row = np.floor(v / P).astype(np.int32)
fv = v / P - row  # 0..1 across the plank
pid = (col_i * 1000 + (row % 24 + 24) % 24).astype(np.int64)
ph = ((pid * 2654435761) % 4294967296) / 4294967296.0
gp, lp = grain_of(11, np.pi / 4)
gm, lm = grain_of(15, -np.pi / 4)
gr = np.where(col_i % 2 == 0, gm, gp)  # the grain along each plank
lr_ = np.where(col_i % 2 == 0, lm, lp)
dx = (ph * 997).astype(np.int32) % N
dy = (ph * 1597).astype(np.int32) % N
iy, ix = (yy.astype(np.int32) + dy) % N, (xx.astype(np.int32) + dx) % N
grain, glines = gr[iy, ix], lr_[iy, ix]
tone = (ph - 0.5) * 2
alb = wood_colour(grain, tone * 1.1) * (1 - 0.22 * glines[..., None])
seam = np.minimum(fv, 1 - fv) * P  # px from the plank's long edge
seam2 = np.minimum(xl, C - xl)  # px from the column edge (the chevron's joint)
edge_d = np.minimum(seam, seam2)
groove = np.clip(1 - edge_d / 2.5, 0, 1)
alb = alb * (1 - 0.55 * groove[..., None])
h = 0.6 - 0.25 * groove + 0.04 * (grain - 0.5)
rough = 0.32 + 0.12 * (1 - grain) + 0.3 * groove  # varnished
save('mjw_floor', alb, h, 2.5, rough, ao_from(h, 3))

# ================= the ceiling: beaded wood planks =================
Pc = N / 16  # 16 planks across (rows running along x)
rowc = np.floor(yy / Pc).astype(np.int32)
fy = yy / Pc - rowc
cuts = {}
cr = np.random.default_rng(31)
for r_ in range(16):  # each row's end joints, staggered (wrapping, so it tiles)
    k = int(cr.integers(2, 4))
    start = cr.random() * N
    lens = cr.random(k) + 0.6
    cuts[r_] = np.sort((start + np.cumsum(lens / lens.sum() * N)) % N)
seg = np.zeros((N, N), np.int32)
joint = np.full((N, N), 1e9, np.float32)
for r_ in range(16):
    m = rowc == r_
    cx_ = cuts[r_]
    xs = xx[m]
    idx = np.searchsorted(cx_, xs) % len(cx_)
    seg[m] = idx + r_ * 10
    dd = np.min(np.abs(((xs[:, None] - cx_[None, :]) + N / 2) % N - N / 2), axis=1)
    joint[m] = dd
ph = ((seg.astype(np.int64) * 2654435761) % 4294967296) / 4294967296.0
gx_, lx_ = grain_of(21, 0.0)
iy, ix = (yy.astype(np.int32) + (ph * 733).astype(np.int32)) % N, (xx.astype(np.int32) + (ph * 1301).astype(np.int32)) % N
grain, glines = gx_[iy, ix], lx_[iy, ix]
alb = wood_colour(grain, (ph - 0.5) * 1.6, base='#5e3423', light='#8a5234', dark='#2f1a10') * (1 - 0.22 * glines[..., None])
ed = np.minimum(fy, 1 - fy) * Pc
vg = np.clip(1 - ed / 4, 0, 1)  # the V-groove between planks
bead = np.sqrt(np.clip(1 - ((fy - 0.5) * Pc / 7.0) ** 2, 0, 1))  # a round bead down each plank's middle (14 px)
bead_sh = np.clip(1 - np.abs(np.abs((fy - 0.5) * Pc) - 8.0) / 1.5, 0, 1)  # its quirks: the narrow grooves either side
jt = np.clip(1 - joint / 2.0, 0, 1)
alb = alb * (1 - 0.5 * vg[..., None] - 0.4 * jt[..., None] - 0.4 * bead_sh[..., None]) * (1 + 0.08 * bead[..., None])
h = 0.55 - 0.3 * vg - 0.2 * jt + 0.12 * bead - 0.1 * bead_sh + 0.03 * (grain - 0.5)
rough = 0.45 + 0.15 * (1 - grain) + 0.3 * vg
save('mjw_ceiling', alb, h, 3.0, rough, ao_from(h, 3))

# ---- previews ----
for p in ('mjw_wall', 'mjw_floor', 'mjw_ceiling'):
    Image.open(f'{p}_albedo.png').crop((0, 0, 1024, 1024)).resize((512, 512), Image.LANCZOS).save(f'/tmp/mjw_preview_{p}.png')
t = Image.new('RGB', (1024, 1024))
for i, p in enumerate(('mjw_wall', 'mjw_floor', 'mjw_ceiling')):
    im = Image.open(f'{p}_albedo.png').resize((256, 256), Image.LANCZOS)
    for a in range(2):
        for b in range(2):
            t.paste(im, ((i % 2) * 512 + a * 256, (i // 2) * 512 + b * 256))
t.save('/tmp/mjw_tiled.png')
# the wall lit (a light from the upper left, a dim room): to see the gold's metal shine, not only its colour
nm = np.asarray(Image.open('mjw_wall_normal.png'), np.float32) / 127.5 - 1
nm /= np.linalg.norm(nm, axis=2, keepdims=True) + 1e-6
L = np.array([-0.45, 0.45, 0.77]); L /= np.linalg.norm(L)
Hv = L + np.array([0, 0, 1.0]); Hv /= np.linalg.norm(Hv)
nl = np.clip((nm * L).sum(2), 0, 1)
nh = np.clip((nm * Hv).sum(2), 0, 1)
wrough = np.asarray(Image.open('mjw_wall_roughness.png'), np.float32) / 255  # the wall's (rough is the ceiling's by now)
gloss = 2 / np.clip(wrough, 0.05, 1) ** 2
spec = nh ** gloss * (gloss + 2) / 8
alb = np.asarray(Image.open('mjw_wall_albedo.png'), np.float32) / 255
met = goldm[..., None]
env = (0.3 + 0.7 * np.clip((nm * L).sum(2), 0, 1) ** 2)[..., None]  # what the metal mirrors: brighter toward the light
lit = alb * (1 - met) * (0.25 + 0.75 * nl[..., None]) + (alb * met) * (0.85 * env + 0.6 * spec[..., None]) \
    + (1 - met) * 0.04 * spec[..., None] + emis * 0.6
Image.fromarray(np.clip(lit[:1024, :1024] * 255, 0, 255).astype(np.uint8)).resize((768, 768), Image.LANCZOS).save('/tmp/mjw_gold_lit.png')
print('ok')
