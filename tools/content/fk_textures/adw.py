# (2026-12-10, owner 10:49 with a picture of a blue and gold art deco fan wallpaper: "add another new block: "Blue Art
# Deco Wallpaper" deco that looks like the thumbnail I've pasted here. flat deep rich blue background with gold art deco
# pattern. no shiny or reflective metallic gold required. the block should emit a warm blue light. the fabric should
# have a silky luxurious velvet finish. palm wood trim decorations for finish. recipe: Blue Fabric x2, gold ore 1x")
# The Blue Art Deco Wallpaper's textures, made by FlameKit: its own drawing of an art deco fan pattern (the owner's
# picture only as the style), seamless:
#   adw_wall    the walls (and the edge and variation sets, as the other wallpapers): overlapping fans in staggered
#               rows (scales), each of fine gold rays ending in dots, a shorter inner fan and a gold lens at its base;
#               the gold flat and matte (no metallic map: the template's, wood); the ground deep blue silk velvet (a
#               even blue with a fine nap, 13:44 owner); _emissive: a warm blue glow from the ground, the gold faintly.
#               2048 px.
#   adw_floor   the floors: dark walnut boards (sawn wood, as the Victorian's mahogany), 1024 px
#   adw_ceiling the ceilings: dark walnut panels with a thin gold bead, 1024 px
import numpy as np
from PIL import Image, ImageDraw

N = 2048
SS = 2
S = N * SS


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32) / 255


def blur(a, s):  # periodic gaussian blur (tiles); any square size
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], s) for i in range(a.shape[2])])
    n = a.shape[0]
    f = np.fft.fftfreq(n)[:, None] ** 2 + np.fft.fftfreq(n)[None, :] ** 2
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * s * s * f)).real.astype(np.float32)


def noise(n, seed, size):
    r = np.random.default_rng(seed)
    z = blur(r.normal(size=(n, n)).astype(np.float32), size)
    return (z - z.min()) / (z.max() - z.min())


def streaks(n, seed, along_px, across_px, angle=0.0):
    r = np.random.default_rng(seed)
    fy = np.fft.fftfreq(n)[:, None]
    fx = np.fft.fftfreq(n)[None, :]
    u = fx * np.cos(angle) + fy * np.sin(angle)
    v = -fx * np.sin(angle) + fy * np.cos(angle)
    spec = np.exp(-(u * along_px) ** 2) * np.exp(-(v * across_px) ** 2)
    z = np.fft.ifft2(np.fft.fft2(r.normal(size=(n, n))) * spec).real
    return ((z - z.min()) / (z.max() - z.min())).astype(np.float32)


def normal_from(h, strength):
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    nz = 1 / np.sqrt(gx * gx + gy * gy + 1)
    return np.dstack([(-gx * nz + 1) * 127.5, (-gy * nz + 1) * 127.5, (nz + 1) * 127.5])


def ao_from(h, s=6, k=3.0):
    return np.clip(1 - np.clip((blur(h, s) - h) * k, 0, 1) * 0.6, 0.35, 1)


FLAT_H = 0.38  # the wall's height, flat, as the game's wallpaper (its relief in the normal map)


def save(prefix, alb, h, strength, rough, ao, flat=False):
    Image.fromarray(np.clip(alb * 255, 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_albedo.png')
    Image.fromarray(np.clip(normal_from(h, strength), 0, 255).astype(np.uint8), 'RGB').save(f'{prefix}_normal.png')
    Image.fromarray(np.clip(rough * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_roughness.png')
    hs = np.full_like(h, FLAT_H) if flat else h
    Image.fromarray(np.clip(np.round(hs * 255), 0, 255).astype(np.uint8), 'L').save(f'{prefix}_height.png')
    Image.fromarray(np.clip(ao * 255, 0, 255).astype(np.uint8), 'L').save(f'{prefix}_ao.png')


# ================= the fans =================
COLS, ROWS = 8, 26        # fans a tile across; rows a tile down (even: the rows alternate half a fan across)
FW = S / COLS             # a fan's width (px at S)
R = FW / 2                # its radius
DY = S / ROWS             # one row below the next (about 0.62 R: the scales overlap)
gold = Image.new('L', (S, S), 0)
gd = ImageDraw.Draw(gold)
tone_img = Image.new('L', (S, S), 0)   # which gold each element gets (0 pale .. 255 amber)
td = ImageDraw.Draw(tone_img)
rng = np.random.default_rng(247)


def wrapped(fn):
    # (2026-12-10 12:06 owner, a screenshot: "there is a seam going down across where the pattern gets cut off") across
    # only: down, the rows are drawn past the tile's top and bottom in their own order (below), so the row that comes
    # after the tile's last one covers it as every lower row covers the one above (with the copies drawn here down as
    # well, the tile's first row was drawn under its last at the bottom edge: a seam where the tiles meet)
    for ox in (-S, 0, S):
        fn(ox, 0)


def fan(cx, cy, tone):
    """One fan with its base at (cx, cy), opening upward: first its half disc cleared (it hides the fans above it),
    then its outer rays with dots, its inner rays with dots, its lens, and a thin arc along its rim."""
    def draw(ox, oy):
        x0, y0 = cx + ox, cy + oy
        if x0 + R < 0 or x0 - R > S or y0 < -2 or y0 - R > S:
            return
        box = [x0 - R, y0 - R, x0 + R, y0 + R]
        gd.pieslice(box, 180, 360, fill=0)            # this fan covers what is behind it
        td.pieslice(box, 180, 360, fill=tone)
        w = max(2, int(R * 0.012))
        n_out = 19
        for k in range(n_out):
            a = np.pi * (0.04 + 0.92 * k / (n_out - 1))   # from right to left over the top
            ex, ey = x0 + np.cos(a) * R * 0.86, y0 - np.sin(a) * R * 0.86
            sx, sy = x0 + np.cos(a) * R * 0.58, y0 - np.sin(a) * R * 0.58
            gd.line([(sx, sy), (ex, ey)], fill=255, width=w)
            r = R * 0.028
            gd.ellipse([ex - r, ey - r, ex + r, ey + r], fill=255)
        n_in = 9
        for k in range(n_in):
            a = np.pi * (0.10 + 0.80 * k / (n_in - 1))
            ex, ey = x0 + np.cos(a) * R * 0.52, y0 - np.sin(a) * R * 0.52
            sx, sy = x0 + np.cos(a) * R * 0.20, y0 - np.sin(a) * R * 0.20
            gd.line([(sx, sy), (ex, ey)], fill=255, width=max(2, w))
            r = R * 0.022
            gd.ellipse([ex - r, ey - r, ex + r, ey + r], fill=255)
        # the lens at the base: a pointed oval standing up
        L, Wl = R * 0.42, R * 0.055
        ts = np.linspace(0, 2 * np.pi, 48)
        gd.polygon([(x0 + Wl * np.sin(t) * (1 - 0.15 * np.cos(t)), y0 - R * 0.06 - L / 2 - L / 2 * np.cos(t)) for t in ts],
                   fill=255)
        # the rim: a thin arc
        gd.arc([x0 - R * 0.97, y0 - R * 0.97, x0 + R * 0.97, y0 + R * 0.97], 180, 360, fill=255, width=max(1, int(w * 0.6)))
    wrapped(draw)


tones = rng.integers(0, 256, (ROWS, COLS))   # each fan's gold (the same fan, the same gold, in every copy of it)
for i in range(-2, ROWS + 2):  # top row first: each lower row covers the bottoms of the fans above it; from two rows
    for j in range(COLS):      # above the tile to two below (ROWS even: row i and row i + ROWS the same fans)
        cx = (j + 0.5 * (i % 2)) * FW
        cy = (i + 1) * DY
        fan(cx, cy, int(tones[i % ROWS, j]))

goldm = np.asarray(gold.resize((N, N), Image.LANCZOS), np.float32) / 255
tone = blur(np.asarray(tone_img.resize((N, N), Image.BILINEAR), np.float32) / 255, 2)

# ================= the wall =================
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
# the ground: deep blue silk velvet: a fine nap along one direction, the pile's tiny grain
BLUE_DEEP, BLUE, BLUE_HI = col('#0c1440'), col('#1a2a72'), col('#33489e')
nap = streaks(N, 23, 90, 2.5, 0.35)
grain = noise(N, 24, 0.9)
# (2026-12-10 13:44 owner "I still see a darker blue stained pattern in the art I don't like") one even blue: the slow
# sheen and the long lustre streaks (darker and lighter patches a block wide) no longer shade it, in the colour or the
# glow; only the fine nap and grain stay, too small to read as patches
t = np.clip(0.42 + 0.06 * (nap - 0.5) + 0.04 * (grain - 0.5), 0, 1)[..., None]
blue = BLUE_DEEP + (BLUE - BLUE_DEEP) * np.clip(t * 1.7, 0, 1) + (BLUE_HI - BLUE) * np.clip(t * 1.7 - 1, 0, 1)
# the gold: flat and matte, ONE clean gold everywhere. (2026-12-10 13:43 owner, a screenshot: "this ugly stain color
# randomly over the block ... It should be a uniform clean golden color": until 0.15.654 each fan was pale gold to
# warm amber by its own tone (tone_img) with a mottle over it, and the amber fans gathered into brown patches.) The
# tones are still drawn (tone_img) so the fans' drawing stays the same; they no longer colour the gold.
GOLD = col('#e6bf62')
g = np.broadcast_to(GOLD, (N, N, 3)).astype(np.float32)
G = goldm[..., None]
wall = blue * (1 - G) + np.clip(g, 0, 1) * G
h = 0.5 + (0.03 * (nap - 0.5) + 0.02 * (grain - 0.5)) * (1 - 0.8 * goldm)   # flat: the velvet's nap only
rough = 0.62 * (1 - goldm) + 0.55 * goldm   # silk velvet: a soft lustre; the gold matte ink (no metallic map)
save('adw_wall', wall, h, 5.0, rough, np.ones((N, N), np.float32), flat=True)
# the glow: a warm blue light from the ground (stronger where its silk catches the light), the gold faintly
GLOW_BLUE = col('#5a6cff')
emis = GLOW_BLUE * 0.30 * (1 - G) + np.clip(g, 0, 1) * 0.45 * G
Image.fromarray(np.clip(emis * 255, 0, 255).astype(np.uint8), 'RGB').save('adw_wall_emissive.png')

# ================= the floor and the ceiling: dark walnut (1024 px), sawn as the Victorian's mahogany =================
M = 1024
my, mx = np.mgrid[0:M, 0:M].astype(np.float32)
EARLY, LATE = col('#4e3424'), col('#21140c')  # walnut: a dark chocolate brown


def smooth(a, b, x):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def sawn(u, v, bid, width, length, seed, along_axis):
    r = np.random.default_rng(seed)
    nb = int(bid.max()) + 1
    vc = r.uniform(-1.2, 2.2, nb) * width
    d0 = r.uniform(0.15, 1.1, nb) * width
    taper = r.uniform(-1, 1, nb) * 0.9 * width / length
    spacing = r.uniform(8.0, 15.0, nb)
    tone_b = r.normal(0, 0.09, nb)
    warm = r.normal(0, 0.04, nb)
    i = bid.astype(int)
    ang = 0.0 if along_axis == 0 else np.pi / 2
    w1 = noise(M, seed + 1, 40) - 0.5
    w2 = noise(M, seed + 2, 9) - 0.5
    turb = streaks(M, seed + 3, 60, 2.0, ang) - 0.5
    depth = d0[i] + taper[i] * (u - length / 2) + 6 * w1
    rr = np.sqrt((v - vc[i] + 4 * w2) ** 2 + depth ** 2)
    years = 1 + 0.35 * (noise(M, seed + 8, 70) - 0.5)
    phase = rr / (spacing[i] * years) + 0.18 * turb
    ring = phase % 1.0
    late = smooth(0.45, 0.90, ring) * (1 - smooth(0.93, 1.0, ring))
    late = late * (0.55 + 0.45 * noise(M, seed + 9, 25))
    fib = streaks(M, seed + 4, 220, 1.2, ang)
    pore = np.clip((streaks(M, seed + 5, 14, 0.9, ang) - 0.62) * 5, 0, 1) * (1 - 0.7 * late)
    flecks = np.clip((noise(M, seed + 6, 0.8) - 0.75) * 6, 0, 1) * 0.5
    base = EARLY * (1 - 0.6 * late[..., None]) + LATE * (0.6 * late[..., None])
    base = base * (1 + 0.12 * (streaks(M, seed + 10, 500, 14, ang) - 0.5)[..., None])
    base = base * (1 + tone_b[i])[..., None] * (1 + np.stack([warm[i], 0 * warm[i], -warm[i]], -1))
    base = base * (0.93 + 0.14 * fib[..., None])
    base = base * (1 - 0.45 * np.clip(pore + flecks, 0, 1)[..., None])
    base = base * (0.92 + 0.08 * noise(M, seed + 7, 120)[..., None])
    hh = 0.012 * late - 0.03 * pore + 0.006 * (fib - 0.5)
    rr_ = 0.32 + 0.08 * (1 - late) + 0.15 * pore
    return np.clip(base, 0, 1), hh, rr_


bw = M / 8
board = np.floor(my / bw)
offs = np.random.default_rng(131).random(8)
q = (mx / M + offs[board.astype(int) % 8]) * 2
seg = np.floor(q) % 2
u_f = (q % 1.0) * (M / 2)
v_f = my - board * bw
floor, fgh, frough = sawn(u_f, v_f, board * 2 + seg, bw, M / 2, 141, 0)
across = np.abs(v_f / bw - 0.5)
along = np.abs(u_f / (M / 2) - 0.5)
gap = np.clip(1 - np.minimum((0.5 - across) * bw, (0.5 - along) * M / 2) / 1.2, 0, 1)
bev = np.clip(1 - np.minimum((0.5 - across) * bw, (0.5 - along) * M / 2) / 4.0, 0, 1)
floor = floor * (1 - 0.65 * gap[..., None]) * (1 - 0.12 * bev[..., None])
fh = 0.55 + fgh - 0.25 * gap - 0.04 * bev
save('adw_floor', floor, fh, 4.0, np.clip(frough + 0.3 * gap, 0, 1), np.clip(1 - 0.5 * gap, 0.4, 1))

pp = M / 4
px_, py_ = mx % pp, my % pp
fx_, fy_ = px_ / pp, py_ / pp
edge = np.minimum(np.minimum(fx_, 1 - fx_), np.minimum(fy_, 1 - fy_))
frame = np.clip((0.12 - edge) * 40, 0, 1)
bevel = np.clip((edge - 0.12) * 25, 0, 1)
bead = np.clip(1 - np.abs(edge - 0.125) * 220, 0, 1)
pid = np.floor(my / pp) * 4 + np.floor(mx / pp)
panel_c, panel_h, panel_r = sawn(px_, py_, pid, pp, pp, 151, 0)
rail = np.minimum(fy_, 1 - fy_) <= np.minimum(fx_, 1 - fx_)
rail_c, rail_h, rail_r = sawn(px_, np.minimum(py_, pp - py_), pid * 2, 0.12 * pp, pp, 161, 0)
stile_c, stile_h, stile_r = sawn(py_, np.minimum(px_, pp - px_), pid * 2 + 1, 0.12 * pp, pp, 171, 1)
fc = np.where(rail[..., None], rail_c, stile_c)
fhh = np.where(rail, rail_h, stile_h)
frr = np.where(rail, rail_r, stile_r)
F = frame[..., None]
ceil = panel_c * (1 - F) + fc * F
ceil = ceil * (0.85 + 0.15 * F) * (1 - 0.25 * np.clip(1 - bevel, 0, 1)[..., None] * (1 - F))
ceil = ceil * (1 - bead[..., None]) + col('#d9b45a') * bead[..., None]
chh = 0.45 + 0.2 * frame + 0.08 * bevel - 0.05 * bead + panel_h * (1 - frame) + fhh * frame
save('adw_ceiling', ceil, chh, 4.0, np.clip(panel_r * (1 - frame) + frr * frame - 0.2 * bead, 0, 1), ao_from(chh, 4))
print('ok')
