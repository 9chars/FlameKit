# (2026-12-10, owner 09:17 with a picture of a red and gold damask wallpaper: "add a new block called "Victorian Gold
# Wallpaper" based from this texture. It should have a deep red rich color combined with ornate golden damask motif
# repeating pattern. the block should be decorated with wood trim pieces around the block like the Cannabis Wallpaper
# block, but use different wood block pieces") The Victorian Gold Wallpaper's textures, made by FlameKit: its own
# drawing of a damask (the owner's picture only as the style: deep red ground, gold motif), seamless:
#   vgw_wall    the walls (and the edge and variation sets, as the Cannabis Wallpaper): a gold damask on deep red,
#               2048 px; _metallic (the gold) and _emissive (12-10 10:19: a warm reddish golden glow over the whole wall; first a faint glow on the gold: polished metal alone mirrors a dim
#               room and reads dark - the Cannabis Wallpaper's lesson, 12-08)
#   vgw_floor   the floors: narrow mahogany boards (sawn wood: growth rings, pores), 1024 px (the texture room: fk_textures.bin's blob is 256 MB at most)
#   vgw_ceiling the ceilings: mahogany panels, 1024 px
# The motif: a palmette (a fan of lobed petals) on a cup, a bud above, a C-scroll and a falling leaf on each side, a drop
# below; mirrored left / right; on a half-drop grid of 4 columns x 3 rows; serpentine vines with small leaves between
# the columns make the ogee lattice. Fine engraved lines cut into the gold (petal ribs, scroll lines).
import numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage

N = 2048
SS = 3              # drawn at 3x, then reduced (smooth edges; fine detail at the smaller size)
S = N * SS
# (2026-12-10 09:45 owner: "could you make the gold pattern smaller and more detailed? it's showing up too large")
# 8 x 6 motifs a tile (was 4 x 3: half the size now)
COLS, ROWS = 8, 6
CW, CH = S / COLS, S / ROWS


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def blur(a, s):  # periodic gaussian blur (tiles); any square size
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], s) for i in range(a.shape[2])])
    n = a.shape[0]
    f = np.fft.fftfreq(n)[:, None] ** 2 + np.fft.fftfreq(n)[None, :] ** 2
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * s * s * f)).real.astype(np.float32)


def noise(n, seed, size):
    """Tileable smooth noise 0..1 with features about `size` px."""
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


FLAT_H = 0.38  # the wall's height, flat, as the game's wallpaper and the Cannabis Wallpaper (its relief in the normal map)


def save(prefix, alb, h, strength, rough, ao, flat=False):
    Image.fromarray(np.clip(alb * 255, 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_albedo.png')
    Image.fromarray(np.clip(normal_from(h, strength), 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_normal.png')
    Image.fromarray(np.clip(rough * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_roughness.png')
    hs = np.full_like(h, FLAT_H) if flat else h
    Image.fromarray(np.clip(np.round(hs * 255), 0, 255).astype(np.uint8), 'L').save(f'{prefix}_height.png')
    Image.fromarray(np.clip(ao * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_ao.png')


# ================= the damask motif (drawn in cell units: x right, y down, 1 = the cell's width) =================
gold_img, gold_d = None, None
line_img, line_d = None, None


def wrap_poly(d, pts, fill):
    """A polygon drawn in every wrapped copy that touches the tile."""
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    for ox in (-S, 0, S):
        for oy in (-S, 0, S):
            if max(xs) + ox < 0 or min(xs) + ox > S or max(ys) + oy < 0 or min(ys) + oy > S:
                continue
            d.polygon([(x + ox, y + oy) for x, y in pts], fill=fill)


def wrap_line(d, pts, fill, width):
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    for ox in (-S, 0, S):
        for oy in (-S, 0, S):
            if max(xs) + ox < -width or min(xs) + ox > S + width or max(ys) + oy < -width or min(ys) + oy > S + width:
                continue
            q = [(x + ox, y + oy) for x, y in pts]
            d.line(q, fill=fill, width=int(width), joint='curve')
            r = width / 2
            for x, y in (q[0], q[-1]):
                d.ellipse([x - r, y - r, x + r, y + r], fill=fill)


class Cell:
    """Places shapes of one motif: (u, v) in cell units around its centre -> tile pixels; mirrored with sx = -1."""
    def __init__(self, cx, cy):
        self.cx, self.cy = cx, cy

    def P(self, u, v, sx=1):
        return (self.cx + sx * u * CW, self.cy + v * CW)

    def poly(self, uv, sx=1, d=None, fill=255):
        wrap_poly(d or gold_d, [self.P(u, v, sx) for u, v in uv], fill)

    def line(self, uv, width, sx=1, d=None, fill=255):
        wrap_line(d or line_d, [self.P(u, v, sx) for u, v in uv], fill, width * CW)


def leaf_shape(x0, y0, ang, length, width, lobes=0, lobe_depth=0.0, bend=0.0, n=40):
    """A pointed leaf / petal from (x0, y0) toward angle `ang` (radians, 0 = up, + = right): widest near 40%, lobed
    edges (acanthus) when lobes > 0, bent sideways by `bend` (cell units at the tip). Returns its outline and its rib."""
    ts = np.linspace(0, 1, n)
    w = width * np.where(ts < 0.4, np.sin(np.pi / 2 * np.minimum(ts, 0.4) / 0.4) ** 0.7,
                         np.clip(np.cos(np.pi / 2 * (np.maximum(ts, 0.4) - 0.4) / 0.6), 0, 1) ** 1.2)
    if lobes:
        w = w * (1 - lobe_depth * np.abs(np.sin(np.pi * lobes * ts)) ** 0.6 * (ts > 0.08))
    du, dv = np.sin(ang), -np.cos(ang)       # along
    pu, pv = np.cos(ang), np.sin(ang)        # across (to the right of "along")
    cu = x0 + du * length * ts + pu * bend * ts ** 2
    cv = y0 + dv * length * ts + pv * bend * ts ** 2
    right = [(cu[i] + pu * w[i], cv[i] + pv * w[i]) for i in range(n)]
    left = [(cu[i] - pu * w[i], cv[i] - pv * w[i]) for i in range(n)][::-1]
    rib = [(cu[i], cv[i]) for i in range(2, int(n * 0.85))]
    return right + left, rib


def scroll(x0, y0, r0, turns, ang0, dirn, width0, width1, n=120):
    """A C-scroll band: a spiral from (x0, y0) outward-in: radius r0 shrinking to 0.25 r0 over `turns`, starting at angle
    ang0 (0 = right, counter-clockwise with dirn = 1), its width width0 -> width1. Returns (outline, centre line)."""
    ts = np.linspace(0, 1, n)
    a = ang0 + dirn * 2 * np.pi * turns * ts
    r = r0 * (1 - 0.75 * ts)
    # the spiral's centre so that it starts at (x0, y0)
    ox, oy = x0 - r0 * np.cos(ang0), y0 + r0 * np.sin(ang0)
    cu, cv = ox + r * np.cos(a), oy - r * np.sin(a)
    w = width0 + (width1 - width0) * ts
    gu, gv = np.gradient(cu), np.gradient(cv)
    gl = np.hypot(gu, gv) + 1e-9
    pu, pv = -gv / gl, gu / gl
    right = [(cu[i] + pu[i] * w[i] / 2, cv[i] + pv[i] * w[i] / 2) for i in range(n)]
    left = [(cu[i] - pu[i] * w[i] / 2, cv[i] - pv[i] * w[i] / 2) for i in range(n)][::-1]
    return right + left, [(cu[i], cv[i]) for i in range(n)]


def motif(c):
    """One damask motif, about 0.8 cell widths wide and 1.25 tall (the cell is 1.33 tall)."""
    for sx in (1, -1):
        # the palmette: 4 lobed petals each side of the centre one, fanning up from the cup
        for k, (ang, ln) in enumerate(((0.22, 0.42), (0.50, 0.37), (0.78, 0.30), (1.05, 0.22))):
            pts, rib = leaf_shape(0.0, 0.08, ang, ln, 0.075, lobes=3, lobe_depth=0.22, bend=0.07 * (k + 1))
            c.poly(pts, sx)
            c.line(rib, 0.007, sx)
        # the cup under the palmette
        c.poly([(0.0, 0.06), (0.16, 0.04), (0.22, 0.08), (0.16, 0.14), (0.05, 0.16), (0.0, 0.155)], sx)
        # the big C-scroll each side: out from the cup, up and curling in
        pts, mid = scroll(0.19, 0.12, 0.13, 0.95, np.pi, -1, 0.060, 0.016)  # curls out and up, away from the axis
        c.poly(pts, sx)
        c.line(mid[8:-14], 0.007, sx)
        # acanthus leaves on the scroll's back, curling out
        for (u, v, a, l, w) in ((0.30, -0.04, 0.55, 0.15, 0.050), (0.44, 0.04, 1.35, 0.12, 0.042)):
            pts, rib = leaf_shape(u, v, a, l, w, lobes=3, lobe_depth=0.25, bend=-0.04)
            c.poly(pts, sx)
            c.line(rib, 0.006, sx)
        # the big falling acanthus leaf each side
        pts, rib = leaf_shape(0.10, 0.16, 2.30, 0.44, 0.095, lobes=4, lobe_depth=0.25, bend=-0.14)
        c.poly(pts, sx)
        c.line(rib, 0.008, sx)
        # leaves beside the bud, curling out
        pts, rib = leaf_shape(0.02, -0.40, 0.95, 0.17, 0.040, lobes=3, lobe_depth=0.35, bend=-0.05)
        c.poly(pts, sx)
        c.line(rib, 0.006, sx)
        # the drop's side leaves
        pts, rib = leaf_shape(0.01, 0.42, 2.6, 0.16, 0.035, lobes=3, lobe_depth=0.35, bend=0.03)
        c.poly(pts, sx)
    # the centre petal (on the axis)
    pts, rib = leaf_shape(0.0, 0.08, 0.0, 0.48, 0.080, lobes=3, lobe_depth=0.22)
    c.poly(pts)
    c.line(rib, 0.008)
    # the bud above: a teardrop with its point up, and a small crown of three petals on it
    ts = np.linspace(0, 2 * np.pi, 80)
    bx = 0.085 * np.sin(ts) * (1 - 0.35 * np.cos(ts))
    by = -0.50 - 0.10 * np.cos(ts) - 0.04 * np.cos(ts) ** 3
    c.poly(list(zip(bx, by)))
    for ang in (-0.5, 0.0, 0.5):
        pts, rib = leaf_shape(0.0, -0.62, ang, 0.08, 0.022)
        c.poly(pts)
    # the drop below: a stem, an inverted fan and a bead
    c.poly([(-0.016, 0.15), (0.016, 0.15), (0.013, 0.42), (-0.013, 0.42)])
    for ang in (2.70, 3.14, 3.58):
        pts, rib = leaf_shape(0.0, 0.40, ang, 0.16 if ang == 3.14 else 0.12, 0.038, lobes=2, lobe_depth=0.3)
        c.poly(pts)
    c.poly([(0.025 * np.cos(t), 0.60 + 0.025 * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 20)])
    # (09:45 "more detailed") a dotted arc over the palmette, small five-petal florets beside it, a second leaflet on
    # each falling leaf, and an engraved ring on the bud
    for k in range(-5, 6):
        a = k * 0.16
        u, v = 0.56 * np.sin(a), 0.10 - 0.56 * np.cos(a) * 0.95
        c.poly([(u + 0.011 * np.cos(t), v + 0.011 * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 12)])
    for sx in (1, -1):
        fu, fv = 0.34, -0.30
        for p in range(5):
            a = p * 2 * np.pi / 5
            pts, rib = leaf_shape(fu, fv, a, 0.055, 0.022)
            c.poly(pts, sx)
        c.poly([(fu + 0.012 * np.cos(t), fv + 0.012 * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 12)], sx, d=line_d)
        pts, rib = leaf_shape(0.30, 0.36, 2.9, 0.12, 0.030, lobes=2, lobe_depth=0.25, bend=0.03)
        c.poly(pts, sx)
        c.line(rib, 0.005, sx)
    c.line([(0.035 * np.sin(t), -0.50 + 0.05 * np.cos(t)) for t in np.linspace(0, 2 * np.pi, 30)], 0.005)
    # beads along the cup's rim
    for k in range(-4, 5):
        u, v = 0.045 * k, 0.175 + 0.0035 * k * k
        c.poly([(u + 0.012 * np.cos(t), v + 0.012 * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 14)], d=line_d, fill=0)
        c.poly([(u + 0.012 * np.cos(t), v + 0.012 * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 14)])


def vines():
    """Serpentine leafy vines between the columns (bulging away from the motif level with it): two adjacent vines frame
    each motif in an ogee. Lobed leaves along them, alternating sides, and small tendril curls."""
    amp = 0.10
    for k in range(COLS):
        x0 = (k + 1) * CW
        sgn = 1 if k % 2 == 0 else -1
        ys = np.linspace(-CH * 0.5, S + CH * 0.5, 500)
        ph = 2 * np.pi * (ys - (CH * 0.5)) / CH
        xs = x0 + sgn * amp * CW * np.cos(ph)
        pts = list(zip(xs, ys))
        wrap_line(gold_d, pts, 255, 0.030 * CW)
        for j, y in enumerate(np.arange(CH / 12, S, CH / 6)):
            phy = 2 * np.pi * (y - CH * 0.5) / CH
            x = x0 + sgn * amp * CW * np.cos(phy)
            side = 1 if j % 2 == 0 else -1
            ang = side * 0.95 + (0.25 if side > 0 else -0.25)
            cu, cv = x / CW, y / CW
            o, rib = leaf_shape(cu, cv, ang, 0.19, 0.055, lobes=3, lobe_depth=0.25, bend=-0.06 * side)
            wrap_poly(gold_d, [(u * CW, v * CW) for u, v in o], 255)
            wrap_line(line_d, [(u * CW, v * CW) for u, v in rib], 255, 0.006 * CW)
            # (09:45 "more detailed") a bead on the vine between two leaves
            yb = y + CH / 12
            xb = x0 + sgn * amp * CW * np.cos(2 * np.pi * (yb - CH * 0.5) / CH)
            r = 0.018 * CW
            wrap_poly(gold_d, [(xb + r * np.cos(t), yb + r * np.sin(t)) for t in np.linspace(0, 2 * np.pi, 16)], 255)
            if j % 3 == 1:  # a tendril curl on the other side
                o, m = scroll(cu - side * 0.015, cv + 0.02, 0.035, 1.2, 0.0 if side < 0 else np.pi, side, 0.012, 0.006)
                wrap_poly(gold_d, [(u * CW, v * CW) for u, v in o], 255)


def draw_damask():
    global gold_img, gold_d, line_img, line_d
    gold_img, line_img = Image.new('L', (S, S), 0), Image.new('L', (S, S), 0)
    gold_d, line_d = ImageDraw.Draw(gold_img), ImageDraw.Draw(line_img)
    vines()
    for j in range(COLS):
        for i in range(ROWS):
            motif(Cell((j + 0.5) * CW, (i + 0.5 + 0.5 * (j % 2)) * CH))
    g = np.asarray(gold_img.resize((N, N), Image.LANCZOS), np.float32) / 255
    l = np.asarray(line_img.resize((N, N), Image.LANCZOS), np.float32) / 255
    # an engraved outline just inside every gold shape (the printed damask's drawn edge)
    inner = ndimage.binary_erosion(g > 0.5, iterations=2)
    ring = inner & ~ndimage.binary_erosion(inner, iterations=1)
    l = np.maximum(l, 0.8 * ndimage.gaussian_filter(ring.astype(np.float32), 0.5))
    return np.clip(g, 0, 1), np.clip(l, 0, 1) * (g > 0.5)


# ================= the wall =================
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
goldm, lines = draw_damask()

# the red ground: deep crimson, a velvet's soft pile (fine noise + a slow sheen) (09:45 owner: "the red back ground color is perfect")
RED_DEEP, RED, RED_HI = col('#3e060c'), col('#6c0b17'), col('#8e1a26')
pile = noise(N, 11, 1.2)
sheen = noise(N, 12, 60)
# (2026-12-10 10:04 owner "would you be able to add a texture to the red part? like a velvet") a crushed velvet: the pile
# lies a different way in each patch (a smooth direction field), so the patches catch the light differently (lighter /
# darker), with soft creases where the crushed pile folds, and a fine nap of fibres along each patch's direction. The
# red's colours and mean stay as the owner liked them (09:45 "the red back ground color is perfect").


def fibres(seed, angle):
    # fine streaks along `angle` (tileable): a fibre nap
    r = np.random.default_rng(seed)
    fy = np.fft.fftfreq(N)[:, None]
    fx = np.fft.fftfreq(N)[None, :]
    u = fx * np.cos(angle) + fy * np.sin(angle)
    v = -fx * np.sin(angle) + fy * np.cos(angle)
    spec = np.exp(-(u * 140) ** 2) * np.exp(-(v * 4.0) ** 2)  # strokes ~140 px long, ~4 px across: brushed pile
    z = np.fft.ifft2(np.fft.fft2(r.normal(size=(N, N))) * spec).real
    return ((z - z.mean()) / (z.std() + 1e-9)).astype(np.float32)


pdir = 2 * np.pi * noise(N, 15, 55)                       # the pile's direction, patch by patch
facing = 0.5 + 0.5 * np.cos(pdir - 0.8)                   # how much each patch's pile faces the light: its sheen
warp = noise(N, 16, 22)
crease = blur(np.clip(1 - np.abs(2 * warp - 1) * 5, 0, 1), 1.5)  # soft folds of the crushed pile
nap = (fibres(17, 0.0) * np.cos(pdir) ** 2 + fibres(18, np.pi / 2) * np.sin(pdir) ** 2
       + fibres(19, np.pi / 4) * np.cos(pdir - np.pi / 4) ** 2 * 0.5)
nap = nap / (np.abs(nap).max() + 1e-9)
velvet = 0.55 * (facing - 0.5) + 0.16 * nap - 0.22 * (crease - crease.mean()) + 0.10 * crease * (facing - 0.5)
velvet = velvet - velvet.mean()
t = np.clip(0.45 + 0.20 * (sheen - 0.5) + 0.10 * (pile - 0.5) + velvet, 0, 1)[..., None]  # (09:45) no shadow: the gold lies flat
red = RED_DEEP + (RED - RED_DEEP) * np.clip(t * 1.6, 0, 1) + (RED_HI - RED) * np.clip(t * 1.6 - 1, 0, 1)
# a tonal damask in the ground (as the picture's darker red shapes): the gold drawn again, blurred and shifted half a
# cell across, a little darker
tonal = blur(np.roll(np.roll(goldm, int(CW / SS / 2), 1), int(CH / SS / 4), 0), 3)
red = red * (1 - 0.18 * tonal[..., None] * (1 - goldm[..., None]))

# the gold: (2026-12-10 09:45 owner "maybe make the gold texture flat as well. it should lay flat with the red
# background") a flat metal print: one gold with a little tone variation, its engraved lines a darker gold; no dome, no
# baked light, no raised edge (the normal map flat over it too); the metal's own shine from the game's light
GOLD, GOLD_LINE, GOLD_HI = col('#d2a13c'), col('#8a5a18'), col('#f0cf78')
tone = noise(N, 14, 40)
foil = GOLD * (0.93 + 0.12 * (tone[..., None] - 0.5)) * (0.95 + 0.05 * noise(N, 13, 2)[..., None])
foil = foil * (1 - lines[..., None]) + GOLD_LINE * lines[..., None]
G = goldm[..., None]
wall = red * (1 - G) + np.clip(foil, 0, 1) * G
h = 0.5 + (0.04 * (pile - 0.5) + 0.03 * nap - 0.03 * crease) * (1 - 0.8 * goldm)  # flat: the velvet's nap and folds, little under the gold ink
rough = 0.85 * (1 - goldm) + 0.32 * goldm            # velvet matte; the gold a satin metal ink, not a mirror
save('vgw_wall', wall, h, 5.0, rough, np.ones((N, N), np.float32), flat=True)
Image.fromarray(np.clip(blur(goldm, 0.6) * 255, 0, 255).astype(np.uint8), 'L').save('vgw_wall_metallic.png')
# the glow: the gold only, faint (bright gold in a dim room), most on its highlights; the red ground none
# (2026-12-10 10:19 owner "could you also make the piece give off a warm reddish golden glow of light?") the whole wall
# glows: the red ground a warm reddish gold from within (stronger where the velvet's pile catches the light), the gold
# brighter; custom_blocks.cpp's GI emissive (the light the block gives its surroundings) is this map's linear mean
WARM, EMBER = col('#ff8c42'), col('#ff3a1e')  # the gold's warm golden light; the red's own ember red (keeps it red)
ground_glow = EMBER * (0.30 * (0.75 + 0.5 * facing) * (0.9 + 0.2 * nap))[..., None]
emis = ground_glow * (1 - G) + (np.clip(foil, 0, 1) * 0.50 + WARM * 0.10) * G
Image.fromarray(np.clip(emis * 255, 0, 255).astype(np.uint8), 'RGB').save('vgw_wall_emissive.png')


# ================= the floor and the ceiling: mahogany (1024 px) =================
# (2026-12-10 10:16 owner on the floor and ceiling: "is there a way to improve the realism on the wood grains ... they
# look too clean and cartoony type style. I'm looking for realism") Sawn wood as a board shows it: the log's growth
# rings cut by the board's face (flat-sawn: arched "cathedral" figure where the cut runs near the pith, near-straight
# lines where it runs far from it), each ring a light earlywood and a dark latewood band, the rings wavering, fine pores
# along the grain (more in the earlywood), long fibre streaks, every board its own log, cut and tone. 1024 px (the
# texture room).
M = 1024
my, mx = np.mgrid[0:M, 0:M].astype(np.float32)
EARLY, LATE = col('#6f3420'), col('#3a160b')  # mahogany: a deep reddish brown


def streaks(n, seed, along_px, across_px, angle=0.0):
    """Tileable noise stretched along `angle` (0 = along x): features about along_px long, across_px wide; 0..1."""
    r = np.random.default_rng(seed)
    fy = np.fft.fftfreq(n)[:, None]
    fx = np.fft.fftfreq(n)[None, :]
    u = fx * np.cos(angle) + fy * np.sin(angle)
    v = -fx * np.sin(angle) + fy * np.cos(angle)
    spec = np.exp(-(u * along_px) ** 2) * np.exp(-(v * across_px) ** 2)
    z = np.fft.ifft2(np.fft.fft2(r.normal(size=(n, n))) * spec).real
    return ((z - z.min()) / (z.max() - z.min())).astype(np.float32)


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def sawn(u, v, bid, width, length, seed, along_axis):
    """A board face: u along the grain (px from the board's start), v across (px from its edge), bid its number;
    width / length its size in px; along_axis 0 = grain along x, 1 = along y (for the noise). Returns colour, height
    (small: grain relief, pores) and roughness."""
    r = np.random.default_rng(seed)
    nb = int(bid.max()) + 1
    vc = r.uniform(-1.2, 2.2, nb) * width          # the pith's place across the board (outside it: straight grain)
    d0 = r.uniform(0.15, 1.1, nb) * width          # how deep under the face the pith runs at the board's middle
    taper = r.uniform(-1, 1, nb) * 0.9 * width / length  # the pith rises / falls along the board: the arches
    spacing = r.uniform(8.0, 15.0, nb)              # px a growth ring
    tone = r.normal(0, 0.09, nb)                    # board to board: lighter / darker
    warm = r.normal(0, 0.04, nb)                    # and a little redder / browner
    i = bid.astype(int)
    ang = 0.0 if along_axis == 0 else np.pi / 2
    w1 = noise(M, seed + 1, 40) - 0.5               # the rings waver
    w2 = noise(M, seed + 2, 9) - 0.5
    turb = streaks(M, seed + 3, 60, 2.0, ang) - 0.5
    depth = d0[i] + taper[i] * (u - length / 2) + 6 * w1
    rr = np.sqrt((v - vc[i] + 4 * w2) ** 2 + depth ** 2)
    # rings are not even: wider and narrower years (a slow change across the radius), and the line wavers gently
    years = 1 + 0.35 * (noise(M, seed + 8, 70) - 0.5)
    phase = rr / (spacing[i] * years) + 0.18 * turb
    ring = phase % 1.0
    late = smooth(0.45, 0.90, ring) * (1 - smooth(0.93, 1.0, ring))   # the dark latewood at a ring's end (soft)
    late = late * (0.55 + 0.45 * noise(M, seed + 9, 25))              # not every ring as dark, nor along its length
    fib = streaks(M, seed + 4, 220, 1.2, ang)
    pore = np.clip((streaks(M, seed + 5, 14, 0.9, ang) - 0.62) * 5, 0, 1) * (1 - 0.7 * late)
    flecks = np.clip((noise(M, seed + 6, 0.8) - 0.75) * 6, 0, 1) * 0.5
    base = EARLY * (1 - 0.6 * late[..., None]) + LATE * (0.6 * late[..., None])
    # mahogany's ribbon figure: long lighter / darker bands along the grain where the fibres interlock
    ribbon = streaks(M, seed + 10, 500, 14, ang) - 0.5
    base = base * (1 + 0.16 * ribbon[..., None])
    base = base * (1 + tone[i])[..., None] * (1 + np.stack([warm[i], 0 * warm[i], -warm[i]], -1))
    base = base * (0.93 + 0.14 * fib[..., None])                     # long fibre streaks
    base = base * (1 - 0.45 * np.clip(pore + flecks, 0, 1)[..., None])  # pores
    base = base * (0.92 + 0.08 * noise(M, seed + 7, 120)[..., None])  # a slow colour drift (the finish, the light)
    h = 0.012 * late - 0.03 * pore + 0.006 * (fib - 0.5)
    rough = 0.34 + 0.08 * (1 - late) + 0.15 * pore
    return np.clip(base, 0, 1), h, rough


# floor: narrow straight boards (8 a tile), their ends staggered, each its own piece of wood
bw = M / 8
board = np.floor(my / bw)
offs = np.random.default_rng(31).random(8)                   # each row's joint place
q = (mx / M + offs[board.astype(int) % 8]) * 2               # two boards per row per tile
seg = np.floor(q) % 2
u_f = (q % 1.0) * (M / 2)                                    # px along the board
v_f = my - board * bw                                        # px across it
floor, fgh, frough = sawn(u_f, v_f, board * 2 + seg, bw, M / 2, 41, 0)
across = np.abs(v_f / bw - 0.5)
along = np.abs(u_f / (M / 2) - 0.5)
gap = np.clip(1 - np.minimum((0.5 - across) * bw, (0.5 - along) * M / 2) / 1.2, 0, 1)   # the seams
bev = np.clip(1 - np.minimum((0.5 - across) * bw, (0.5 - along) * M / 2) / 4.0, 0, 1)   # a small eased edge
floor = floor * (1 - 0.65 * gap[..., None]) * (1 - 0.12 * bev[..., None])
fh = 0.55 + fgh - 0.25 * gap - 0.04 * bev
save('vgw_floor', floor, fh, 4.0, np.clip(frough + 0.3 * gap, 0, 1), np.clip(1 - 0.5 * gap, 0.4, 1))

# ceiling: square panels (4 x 4 a tile) in a raised frame, a thin gold bead round each panel; the panel one wide board
# (grain across x), the frame's rails along x and its stiles along y
pp = M / 4
px_, py_ = mx % pp, my % pp
fx_, fy_ = px_ / pp, py_ / pp
edge = np.minimum(np.minimum(fx_, 1 - fx_), np.minimum(fy_, 1 - fy_))
frame = np.clip((0.12 - edge) * 40, 0, 1)
bevel = np.clip((edge - 0.12) * 25, 0, 1)
bead = np.clip(1 - np.abs(edge - 0.125) * 220, 0, 1)
pid = np.floor(my / pp) * 4 + np.floor(mx / pp)
panel_c, panel_h, panel_r = sawn(px_, py_, pid, pp, pp, 51, 0)
rail = np.minimum(fy_, 1 - fy_) <= np.minimum(fx_, 1 - fx_)    # top / bottom rails (grain along x)
rail_c, rail_h, rail_r = sawn(px_, np.minimum(py_, pp - py_), pid * 2, 0.12 * pp, pp, 61, 0)
stile_c, stile_h, stile_r = sawn(py_, np.minimum(px_, pp - px_), pid * 2 + 1, 0.12 * pp, pp, 71, 1)
fc = np.where(rail[..., None], rail_c, stile_c)
fhh = np.where(rail, rail_h, stile_h)
frr = np.where(rail, rail_r, stile_r)
F = frame[..., None]
ceil = panel_c * (1 - F) + fc * F
ceil = ceil * (0.85 + 0.15 * F) * (1 - 0.25 * np.clip(1 - bevel, 0, 1)[..., None] * (1 - F))
ceil = ceil * (1 - bead[..., None]) + col('#c99a3a') * bead[..., None]
chh = 0.45 + 0.2 * frame + 0.08 * bevel - 0.05 * bead + panel_h * (1 - frame) + fhh * frame
save('vgw_ceiling', ceil, chh, 4.0, np.clip(panel_r * (1 - frame) + frr * frame - 0.2 * bead, 0, 1), ao_from(chh, 4))

# ================= previews =================
im = np.asarray(Image.open('vgw_wall_albedo.png'), np.float32) / 255
t4 = np.tile(im, (2, 2, 1))
Image.fromarray((t4 * 255).astype(np.uint8)).resize((1024, 1024), Image.LANCZOS).save('/tmp/vgw_tiled.png')
print('ok')
