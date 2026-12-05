# (2026-12-05, owner "a sparkling diamond block. one that is clean cut shiney and showing flat cut pieces of diamond";
# 14:56 after seeing the cut-gem pieces in game: "they need to be flat cut like a completely flat solid block of
# diamond. maybe add some gold flakes and natural mineral particles with it?") The Diamond Block's textures, made by
# FlameKit (not game art): seamless (tileable) 2048 px, ONE flat, polished slab of diamond: icy white with soft
# clouding seen in depth (blurred layers), faint internal feathers (cleavage planes, pale lines under the surface) with
# a hint of fire along a few, gold flakes caught inside (angular, each at its own tilt so some flash bright and some lie
# darker, a few deeper and softer), and small natural mineral specks (graphite black, garnet red, olivine green,
# brown), also some deeper. The surface is completely flat (flat normal, flat height) and mirror-smooth.
# Writes diamond_{albedo,normal,roughness,height,ao}.png and /tmp/diamond_tiled_4x4.png (the tiling check).
import numpy as np
from PIL import Image, ImageDraw
N = 2048
FMIN = 4  # (as jade_marble.py) no feature bigger than a quarter of the texture, so tiling shows no big patch
rng = np.random.default_rng(250)


def fnoise(beta, seed, fmin=None):
    fmin = FMIN if fmin is None else fmin
    r = np.random.default_rng(seed)
    f = np.fft.fftfreq(N)[:, None] ** 2 + np.fft.fftfreq(N)[None, :] ** 2
    f[0, 0] = 1
    hp = (np.sqrt(f) * N >= fmin).astype(float)
    z = np.fft.ifft2(np.fft.fft2(r.normal(size=(N, N))) * f ** (-beta / 4) * hp).real
    return ((z - z.min()) / (z.max() - z.min())).astype(np.float32)


def blur(a, s):  # periodic gaussian blur (tiles)
    if a.ndim == 3:
        return np.dstack([blur(a[..., i], s) for i in range(a.shape[2])])
    f = np.fft.fftfreq(N)[:, None] ** 2 + np.fft.fftfreq(N)[None, :] ** 2
    return np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * s * s * f)).real.astype(np.float32)


def warp(a, wx, wy):  # sample a (periodic) at (x+wx, y+wy), bilinear
    y, x = np.mgrid[0:N, 0:N].astype(np.float32)
    X = (x + wx) % N
    Y = (y + wy) % N
    x0 = np.floor(X).astype(np.int32)
    y0 = np.floor(Y).astype(np.int32)
    fx = X - x0
    fy = Y - y0
    x0 %= N  # (a tiny negative % N can round to N in float32)
    y0 %= N
    x1 = (x0 + 1) % N
    y1 = (y0 + 1) % N
    return (a[y0, x0] * (1 - fx) * (1 - fy) + a[y0, x1] * fx * (1 - fy) + a[y1, x0] * (1 - fx) * fy + a[y1, x1] * fx * fy).astype(np.float32)


def lines(beta, seed, wamp, width):  # thin wandering lines: the zero line of a warped noise (feathers inside)
    z = fnoise(beta, seed) - 0.5
    z = warp(z, (fnoise(4.2, seed + 1) - 0.5) * wamp, (fnoise(4.2, seed + 2) - 0.5) * wamp)
    g = np.hypot(np.roll(z, -1, 1) - np.roll(z, 1, 1), np.roll(z, -1, 0) - np.roll(z, 1, 0)) * 0.5
    d = np.abs(z) / (blur(g, 3) + 1e-5)
    k = np.clip((fnoise(3.0, seed + 3) - 0.45) * 2.5, 0, 1)  # each feather fades in and out along its length
    return (np.exp(-(d / width) ** 2) * k).astype(np.float32)


def glints(count, seed, where):
    """Straight cleavage glints inside the stone: short bright streaks on diamond's own planes (3 directions 60 degrees
    apart), drawn at 2x and wrapping. Returns their strength (0..1) and a 0..1 value per glint (its fire hue)."""
    r = np.random.default_rng(seed)
    S = 2 * N
    st = Image.new('L', (S, S), 0)
    hu = Image.new('L', (S, S), 0)
    ds, dh = ImageDraw.Draw(st), ImageDraw.Draw(hu)
    base = r.random() * np.pi
    placed = 0
    while placed < count:
        x, y = r.random() * N, r.random() * N
        if r.random() > where[int(y), int(x)]:
            continue
        placed += 1
        a = base + r.integers(3) * np.pi / 3 + r.normal() * 0.04
        L = 25 * (12 ** r.random())
        w = 1 + 2.5 * r.random() ** 2
        v = int(60 + 195 * r.random())
        h = int(255 * r.random())
        steps = 6  # brighter in the middle, fading to both ends
        for k in range(steps):
            t0, t1 = k / steps, (k + 1) / steps
            fade = np.sin(np.pi * (t0 + t1) / 2)
            for ox in (-N, 0, N):
                for oy in (-N, 0, N):
                    p0 = (2 * (x + ox + np.cos(a) * L * (t0 - 0.5)), 2 * (y + oy + np.sin(a) * L * (t0 - 0.5)))
                    p1 = (2 * (x + ox + np.cos(a) * L * (t1 - 0.5)), 2 * (y + oy + np.sin(a) * L * (t1 - 0.5)))
                    if max(p0[0], p1[0]) < -8 or min(p0[0], p1[0]) > S + 8 or max(p0[1], p1[1]) < -8 or min(p0[1], p1[1]) > S + 8:
                        continue
                    ds.line([p0, p1], fill=int(v * fade), width=max(1, int(2 * w * (0.4 + 0.6 * fade))))
                    dh.line([p0, p1], fill=h, width=max(1, int(2 * w * (0.4 + 0.6 * fade))))
    return (np.asarray(st.resize((N, N), Image.BOX), np.float32) / 255,
            np.asarray(hu.resize((N, N), Image.NEAREST), np.float32) / 255)


def col(hx):
    return np.array([int(hx[i:i + 2], 16) for i in (1, 3, 5)], np.float32)


def lerp(a, c2, t):
    t = np.clip(t, 0, 1)[..., None]
    return a * (1 - t) + c2 * t


def stamps(count, size_lo, size_hi, sides_lo, sides_hi, seed, where):
    """count angular flakes (random polygons), drawn at 2x and reduced (smooth edges), wrapping at the edges. Returns
    coverage (0..1), each flake's own value (0..1: its tilt, which sets how bright it is) and its own direction (0..1 of
    a turn: which way it is tilted, for the normal map) where it lies. where: a 0..1 map; flakes are placed where it is
    high (clusters)."""
    r = np.random.default_rng(seed)
    S = 2 * N
    cov = Image.new('L', (S, S), 0)
    val = Image.new('L', (S, S), 0)
    azi = Image.new('L', (S, S), 0)
    dc, dv, da = ImageDraw.Draw(cov), ImageDraw.Draw(val), ImageDraw.Draw(azi)
    placed = 0
    while placed < count:
        x, y = r.random() * N, r.random() * N
        if r.random() > where[int(y), int(x)]:
            continue
        placed += 1
        size = size_lo * (size_hi / size_lo) ** r.random()
        k = r.integers(sides_lo, sides_hi + 1)
        ang = np.sort(r.random(k) * 2 * np.pi)
        stretch = 0.45 + 0.55 * r.random()  # flakes are thin and long more often than round
        rot = r.random() * np.pi
        rad = size * (0.55 + 0.45 * r.random(k))
        px = np.cos(ang) * rad
        py = np.sin(ang) * rad * stretch
        qx = px * np.cos(rot) - py * np.sin(rot)
        qy = px * np.sin(rot) + py * np.cos(rot)
        v = int(30 + 225 * r.random() ** 0.7)
        az = int(r.integers(256))
        for ox in (-N, 0, N):
            for oy in (-N, 0, N):
                pts = [(2 * (x + a + ox), 2 * (y + b + oy)) for a, b in zip(qx, qy)]
                if max(p[0] for p in pts) < 0 or min(p[0] for p in pts) > S or max(p[1] for p in pts) < 0 or min(p[1] for p in pts) > S:
                    continue
                dc.polygon(pts, fill=255)
                dv.polygon(pts, fill=v)
                da.polygon(pts, fill=az)
    c = np.asarray(cov.resize((N, N), Image.BOX), np.float32) / 255
    v = np.asarray(val.resize((N, N), Image.BOX), np.float32) / 255
    a = np.asarray(azi.resize((N, N), Image.NEAREST), np.float32) / 256
    return c, np.where(c > 0.01, v / np.maximum(c, 1e-3), 0).clip(0, 1), a


# ---- the diamond itself: icy white, soft clouds in depth, faint feathers ----
n1, n2, n3, nf = fnoise(2.8, 1, 6), fnoise(3.4, 2, 6), fnoise(2.0, 3), fnoise(1.2, 4)
c = lerp(col('#d2dbe6'), col('#f1f5fa'), np.clip(0.55 + 0.8 * (n1 - 0.5), 0, 1))  # silvery white: it mirrors its surroundings
c = lerp(c, col('#c3d0e0'), np.clip((n2 - 0.62) * 2.2, 0, 1) * 0.4)  # cool grey-blue clouds, deeper in the stone
c = lerp(c, col('#eef1f4'), np.clip((n3 - 0.55) * 2, 0, 1) * 0.4)
f1 = lines(4.6, 11, 200, 1.4)
f2 = lines(4.2, 21, 140, 0.9)
fire_mask = np.clip((fnoise(3.0, 31) - 0.62) * 4, 0, 1)
hue = fnoise(3.6, 32)  # along a feather the colour of its fire changes
fire = np.dstack([0.5 + 0.5 * np.cos(2 * np.pi * (hue + k / 3)) for k in range(3)]).astype(np.float32)
fire = col('#c8d8ff') * 0.4 + fire * 255 * 0.6
c = lerp(c, col('#ffffff'), blur(f1, 1.5) * 0.55)  # feathers: pale planes inside, soft (they are under the surface)
c = lerp(c, col('#d6e0ec'), blur(f2, 1.0) * 0.35)
c = lerp(c, fire, blur(f1 * fire_mask, 2.0) * 0.35)
c = 0.55 * c + 0.45 * blur(c, 6)  # depth: a clear stone shows what lies under its flat face, softened
# cleavage glints: deep ones soft and faint, near ones crisp; a third carry fire (rainbow along the plane)
gw = np.clip((fnoise(3.0, 61) - 0.25) * 1.6, 0.1, 1)
gd, _ = glints(500, 62, gw)
gn, gh = glints(260, 63, gw)
c = lerp(c, col('#7f93ab'), blur(gd, 2.0) * 0.55)  # deep planes: steel-blue lines (light leaves there), a bright core
c = lerp(c, col('#ffffff'), blur(gd, 0.8) * 0.6)
gfire = np.dstack([0.5 + 0.5 * np.cos(2 * np.pi * (gh + k / 3)) for k in range(3)]).astype(np.float32) * 255
gf = (fnoise(3.0, 65) > 0.6).astype(np.float32)  # where the near glints show fire
c = lerp(c, col('#8ea1b8'), blur(gn, 2.2) * 0.45)  # each near glint's shadow side
c = lerp(c, 0.65 * gfire + 0.35 * col('#ffffff'), np.clip(gn * 1.4, 0, 1) * 0.85 * gf)
c = lerp(c, col('#ffffff'), np.clip(gn * 1.4, 0, 1) * (1 - gf))

# ---- natural mineral specks: graphite, garnet, olivine, brown; some deep (soft, faint) ----
spots = np.clip((fnoise(3.0, 41) - 0.3) * 1.6, 0.05, 1)  # where inclusions gather
kinds = [('#1c1f24', 900, 0.9), ('#7a1d26', 260, 0.85), ('#4f6b2c', 220, 0.8), ('#6a4f33', 300, 0.8)]
for i, (hx, count, strength) in enumerate(kinds):
    cov, v, _ = stamps(count, 1.0, 3.6, 4, 7, 100 + i, spots)
    deep = stamps(count // 2, 1.5, 4.5, 4, 7, 200 + i, spots)[0]
    tint = col(hx)[None, None, :] * (0.75 + 0.5 * v[..., None])
    c = c * (1 - (cov * strength)[..., None]) + tint * (cov * strength)[..., None]
    c = lerp(c, col(hx), blur(deep, 1.8) * 0.35)
# fine dust of tiny pale and grey points
dust = (rng.random((N, N)) < 0.0025).astype(np.float32)
c = lerp(c, col('#9aa4b0'), blur(dust, 0.7) * 0.9)

# ---- gold flakes: angular, each at its own tilt (bright where it faces the light), a few deep and soft ----
gold_where = np.clip((fnoise(3.2, 51) - 0.35) * 1.8, 0.04, 1)
g_cov, g_tilt, g_azi = stamps(760, 4.0, 20.0, 4, 8, 52, gold_where)
g_deep = stamps(380, 4.0, 14.0, 4, 7, 53, gold_where)[0]
shade = np.clip(g_tilt + 0.15 * (fnoise(1.0, 54) - 0.5), 0, 1)
gold = lerp(lerp(np.broadcast_to(col('#7a5418'), (N, N, 3)), col('#c9952f'), np.clip(shade * 1.8, 0, 1)), col('#ffe6a0'), np.clip(shade * 2 - 1.1, 0, 1))
c = lerp(c, col('#b9883a'), blur(g_deep, 2.2) * 0.45)
c = c * (1 - g_cov[..., None]) + gold * g_cov[..., None]
gold_edge = np.clip(blur(g_cov, 1.2) - g_cov, 0, 1)  # a thin warm glow where the stone meets the flake
c = lerp(c, col('#f2d58a'), gold_edge * 0.5)
c = c * (0.985 + 0.03 * nf[..., None])

# ---- sparkle (owner 15:08 "anyway to make the block itself sparkle?"): thousands of tiny mirror points, each tilted
# its own way in the normal map, so different ones catch the light as the player or the light moves (how glitter
# works); the gold flakes are tilted mirrors too (they flash gold). The face still reads flat: the points are 2-4 px,
# and the height map stays flat. Further away the normal map's smaller levels average the tilts out (it calms down).
sp_cov, sp_val, sp_azi = stamps(12000, 1.8, 4.2, 4, 5, 71, np.ones((N, N), np.float32))
c = lerp(c, col('#ffffff'), sp_cov * (0.25 + 0.5 * sp_val))  # a faint bright point even off the light


def tilted(cov, tilt, azi):  # a normal tilted by tilt (radians) toward azi (turns), where cov
    return np.sin(tilt) * np.cos(2 * np.pi * azi) * cov, np.sin(tilt) * np.sin(2 * np.pi * azi) * cov


sx, sy = tilted(sp_cov, np.radians(4 + 30 * sp_val), sp_azi)
gx, gy = tilted(g_cov, np.radians(4 + 26 * g_tilt), g_azi)
nx = (sx + gx).astype(np.float32)
ny = (sy + gy).astype(np.float32)
nz = np.sqrt(np.clip(1 - nx ** 2 - ny ** 2, 0.05, 1)).astype(np.float32)
h = np.full((N, N), 0.5, np.float32)
# the points a little less sharp than the face (0.12): a mirror point that small flashes only when its tilt is just right;
# a slightly wider highlight lets enough of them catch the light at any moment to sparkle
rough = (0.03 + 0.015 * nf) * (1 - sp_cov) + 0.12 * sp_cov
rough = rough * (1 - g_cov) + 0.08 * g_cov
ao = np.ones((N, N), np.float32)


def save(a, name, mode):
    Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), mode).save(f'diamond_{name}.png')


save(c, 'albedo', 'RGB')
save(np.dstack([(nx + 1) * 127.5, (ny + 1) * 127.5, (nz + 1) * 127.5]), 'normal', 'RGB')
save(rough * 255, 'roughness', 'L')
save(h * 255, 'height', 'L')
save(ao * 255, 'ao', 'L')
img = Image.open('diamond_albedo.png')
tile = Image.new('RGB', (4 * N, 4 * N))
for i in range(4):
    for j in range(4):
        tile.paste(img, (i * N, j * N))
tile = tile.resize((2048, 2048), Image.LANCZOS)
tile.save('/tmp/diamond_tiled_4x4.png')
print('ok')
