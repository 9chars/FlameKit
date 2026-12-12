# (2026-12-11, owner 18:59 "I don't like how the in game object looks for the radio. I would like you to build your own
# block design that looks magical and could pass for some radio technology"; 19:08 picked design I "looks cool, but make
# it look more realistic?"; 19:10 "maybe give it a bit weathered look so it doesnt look so perfect and clean?"; 19:15
# "looks good") The Arcane Speaker Block's textures, made by FlameKit:
#   asb_wall    the walls, the ceilings' edge band and variation: 2 x 2 speaker panels a tile (a panel per 2 m): a walnut
#               frame of four mitred boards (long grain, pores, a shade per board), a raised brass bezel with slotted
#               screws, a punched brass grille (round holes, speaker cloth behind lit soft blue from the middle), faceted
#               blue gems in four-prong brass settings at the frame's corners; weathered: scratches, dents, sun-faded
#               wood, chipped varnish at the edges, tarnish, verdigris in the recesses, dust settled low. 2048 px.
#               _emissive: the grille's blue and the gems; _metallic: the brass.
#   asb_floor   the floors and ceilings: weathered walnut planks (0.5 m wide, staggered butt joints). 1024 px.
# The height maps stay FLAT (0.38) as the wallpapers' and the Ministry Magic Block's: the relief is in the normal map.
# Design scripts and previews: tools/content/fk_textures/asb_preview.png (the preview the owner approved).
import numpy as np
from PIL import Image
from mmb import blur, noise, smooth, col

FLAT_H = 0.38


def aniso(n, seed, s_along, s_across, along_x):
    # smooth noise stretched along the grain (an anisotropic gaussian filter in the frequency domain)
    z = np.random.default_rng(seed).normal(size=(n, n)).astype(np.float32)
    fx = np.fft.fftfreq(n)[None, :]; fy = np.fft.fftfreq(n)[:, None]
    sx, sy = (s_along, s_across) if along_x else (s_across, s_along)
    r = np.fft.ifft2(np.fft.fft2(z) * np.exp(-2 * np.pi ** 2 * (sx * sx * fx * fx + sy * sy * fy * fy))).real
    return ((r - r.min()) / (r.max() - r.min())).astype(np.float32)


def normal_map(h, strength):
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    nz = 1 / np.sqrt(gx * gx + gy * gy + 1)
    return np.dstack([(-gx * nz + 1) * 127.5, (-gy * nz + 1) * 127.5, (nz + 1) * 127.5])


def save(prefix, maps):
    for name, a in maps.items():
        mode = 'RGB' if a.ndim == 3 else 'L'
        Image.fromarray(np.clip(np.round(a * (1 if name == 'normal' else 255)), 0, 255).astype(np.uint8), mode).save(f'{prefix}_{name}.png')


class Space:
    """The design is drawn in a 1024-unit space (the approved preview's) at any pixel size: pixel-sized filters scale."""
    def __init__(self, n, design=1024):
        self.n, self.D, self.S = n, design, n / design
        y, x = np.mgrid[0:n, 0:n].astype(np.float32)
        self.xx, self.yy = x / self.S, y / self.S

    def noise(self, seed, size): return noise(self.n, seed, size * self.S)
    def blur(self, a, s): return blur(a, s * self.S)
    def aniso(self, seed, sa, sc, along_x): return aniso(self.n, seed, sa * self.S, sc * self.S, along_x)

    def wrapd(self, x0, y0):
        D = self.D
        return (self.xx - x0 + D / 2) % D - D / 2, (self.yy - y0 + D / 2) % D - D / 2


def weather_marks(sp, seed, n_scratch, n_dent):
    wr = np.random.default_rng(seed)
    scr = np.zeros((sp.n, sp.n), np.float32); dent = np.zeros((sp.n, sp.n), np.float32)
    for _ in range(n_scratch):
        x0, y0 = wr.random() * sp.D, wr.random() * sp.D
        ang = wr.normal(0, 0.5) + (0 if wr.random() < 0.5 else np.pi / 2)
        L, w = 20 + wr.random() * 90, 0.6 + wr.random() * 0.8
        dx, dy = sp.wrapd(x0, y0)
        t = dx * np.cos(ang) + dy * np.sin(ang); d = np.abs(-dx * np.sin(ang) + dy * np.cos(ang))
        m = (np.abs(t) < L / 2) & (d < w + 1)
        scr = np.maximum(scr, m * np.clip(1 - d / (w + 1), 0, 1) * (0.4 + 0.6 * wr.random()) * np.clip(1 - np.abs(t) / (L / 2), 0, 1) ** 0.3)
    for _ in range(n_dent):
        x0, y0 = wr.random() * sp.D, wr.random() * sp.D; r0 = 4 + wr.random() * 14
        dx, dy = sp.wrapd(x0, y0)
        dent = np.maximum(dent, np.clip(1 - (dx * dx + dy * dy) / (r0 * r0), 0, 1) * (0.5 + 0.5 * wr.random()))
    return scr, dent


def asb_wall(n=2048):
    sp = Space(n); xx, yy = sp.xx, sp.yy
    rng = np.random.default_rng(5)
    lx = (xx % 512) - 256; ly = (yy % 512) - 256
    ax, ay = np.abs(lx), np.abs(ly)
    pid = (np.floor(xx / 512) + 2 * np.floor(yy / 512)).astype(int)
    # walnut frame: four boards a panel, mitred (a top / bottom board where |y| >= |x|)
    horiz = ay >= ax
    board = np.where(horiz, np.where(ly < 0, 0, 1), np.where(lx < 0, 2, 3)) + pid * 4
    along = np.where(horiz, xx, yy); across = np.where(horiz, yy, xx)
    warp = sp.noise(31, 50) * 40 + sp.noise(32, 12) * 6
    off = (board * 97.0) % 400
    ring = np.sin((across + warp + off) / 7.5 + np.sin((along + off * 3) / 140) * 2.2)
    fib = np.where(horiz, sp.aniso(41, 24, 1.3, True), sp.aniso(42, 24, 1.3, False))
    pore = np.where(horiz, sp.aniso(43, 9, 0.7, True), sp.aniso(44, 9, 0.7, False))
    pores = smooth(0.66, 0.74, pore)
    tone = 0.85 + 0.3 * ((board * 0.37) % 1)
    wood = col('#3b2416') * (1 - (0.5 + 0.5 * ring)[..., None]) + col('#6b4529') * (0.5 + 0.5 * ring)[..., None]
    wood = wood * (0.8 + 0.4 * fib[..., None]) * tone[..., None]
    wood = wood * (1 - pores[..., None] * 0.4)
    fe = np.minimum(256 - ax, 256 - ay)
    miter = np.abs(ax - ay) * 0.7071
    h = 0.62 + 0.012 * ring + 0.01 * fib
    h -= (1 - smooth(0, 7, fe)) * 0.12
    h -= (1 - smooth(0, 1.6, miter)) * 0.05 * (fe > 3)
    rough = np.full((n, n), 0.42, np.float32)
    wearv = np.clip(sp.noise(51, 20) * 1.6 - 0.5, 0, 1) * (1 - smooth(0, 30, fe))
    rough += wearv * 0.35
    alb = wood * (1 + wearv[..., None] * 0.25)
    metal = np.zeros((n, n), np.float32)
    # brass bezel (raised) and the punched grille
    B = 196
    plate = (ax < B) & (ay < B)
    pe = np.minimum(B - ax, B - ay)
    bez = plate & (pe < 20); gr = plate & (pe >= 20)
    tarn = sp.noise(61, 25); smudge = sp.noise(62, 6)
    brass = col('#d2a24c') * (0.8 + 0.3 * tarn[..., None]) * (0.93 + 0.12 * smudge[..., None])
    brass = brass * (1 - (1 - tarn[..., None]) * 0.15) + col('#4a4630') * (1 - tarn[..., None]) ** 3 * 0.12
    h = np.where(bez, 0.66 + 0.04 * np.sin(np.clip(pe / 20, 0, 1) * np.pi), h)
    h = np.where(gr, 0.56, h)
    P = 11.0
    row = np.floor(yy / (P * 0.866))
    hx = ((xx + (row % 2) * P / 2) % P) - P / 2; hy = (yy % (P * 0.866)) - P * 0.866 / 2
    hr = np.sqrt(hx * hx + hy * hy)
    inner = (gr & (pe > 28)).astype(np.float32)
    hole_t = (1 - smooth(3.0, 4.2, hr)) * inner
    h = h - hole_t * 0.12
    alb = np.where(plate[..., None], brass, alb)
    metal = np.where(plate, 1.0, metal)
    rough = np.where(plate, 0.28 + 0.25 * (1 - tarn), rough)
    rd = np.sqrt(lx * lx + ly * ly)
    glow = np.clip(1 - rd / 260, 0, 1) ** 1.3
    cloth = col('#141a26') * (0.75 + 0.25 * np.sin(xx * 2.1)[..., None] * np.sin(yy * 2.1)[..., None])
    alb = alb * (1 - hole_t[..., None]) + cloth * hole_t[..., None]
    metal = metal * (1 - hole_t); rough = rough * (1 - hole_t) + 0.9 * hole_t
    emi = col('#4d9cff') * (hole_t * glow)[..., None] * 0.75
    grime = (1 - smooth(18, 26, pe)) * smooth(14, 20, pe)
    alb = alb * (1 - grime[..., None] * 0.35)
    # slotted screws on the bezel, three a side
    for t in (-120, 0, 120):
        for (sx, sy) in ((t, -186), (t, 186), (-186, t), (186, t)):
            dx = lx - sx; dy = ly - sy; d = np.sqrt(dx * dx + dy * dy)
            head = d < 6.5
            ang = rng.random() * np.pi
            slot = head & (np.abs(dx * np.sin(ang) - dy * np.cos(ang)) < 1.1)
            h = np.where(head, 0.71 + 0.03 * (1 - (d / 6.5) ** 2), h); h = np.where(slot, 0.68, h)
            alb = np.where(head[..., None], col('#8d6a32') * (0.9 + 0.2 * tarn[..., None]), alb)
    # faceted gems in brass settings at the frame's corners
    for sx in (-1, 1):
        for sy in (-1, 1):
            dx = lx - sx * 226; dy = ly - sy * 226; d = np.sqrt(dx * dx + dy * dy); a = np.arctan2(dy, dx)
            setting = d < 21; gem = d < 13
            prong = setting & ~gem & (np.cos(a * 4) > 0.85)
            h = np.where(setting, 0.7 - d / 300, h); h = np.where(prong, 0.76, h)
            alb = np.where(setting[..., None], brass, alb); metal = np.where(setting, 1.0, metal); rough = np.where(setting, 0.3, rough)
            fac = np.floor((a + np.pi) / (2 * np.pi) * 8)
            dome = np.sqrt(np.clip(1 - (d / 13) ** 2, 0, 1))
            h = np.where(gem, 0.72 + 0.07 * dome * (0.85 + 0.15 * np.cos(fac * 1.3)) + 0.02 * (d < 6), h)
            gc = col('#1d4fb0') * (0.55 + 0.45 * (fac % 2)[..., None] * 0.6 + 0.3 * dome[..., None])
            alb = np.where(gem[..., None], gc, alb); metal = np.where(gem, 0, metal); rough = np.where(gem, 0.05, rough)
            emi = emi + col('#5aa8ff') * (gem * (0.35 + 0.65 * (1 - d / 13)))[..., None] * 0.7
    # weathering
    scr, dent = weather_marks(sp, 77, 140, 40)
    scr = scr * np.where(gr, 0.3, 1.0)
    h = h - dent * 0.025 - scr * 0.01
    isw = (metal < 0.5) & ~plate
    fade = np.clip(sp.noise(81, 70) * 1.8 - 0.6, 0, 1)
    chipv = smooth(0.6, 0.7, sp.noise(82, 3)) * (1 - smooth(4, 11, fe)) * isw
    wood_w = alb * (1 + fade[..., None] * 0.22)
    wood_w = wood_w * (1 - chipv[..., None]) + col('#6e5036') * (0.8 + 0.3 * fib[..., None]) * chipv[..., None]
    wood_w = wood_w * (1 - pores[..., None] * 0.25) + col('#c9b9a0') * scr[..., None] * 0.35
    alb = np.where(isw[..., None], wood_w, alb)
    rough = np.where(isw, np.clip(rough + 0.15 + fade * 0.2 + chipv * 0.3, 0, 1), rough)
    recess = np.clip((sp.blur(h, 5) - h) * 25, 0, 1)
    blot = np.clip(sp.noise(83, 18) * 2 - 0.8, 0, 1)
    isb = metal > 0.5
    verd = np.clip(recess * 2.0 + blot * 0.25, 0, 1) * np.clip(sp.noise(84, 6) * 1.6 - 0.1, 0, 1) * (1 - hole_t)
    brass_w = alb * (1 - (blot * np.where(gr, 0.35, 1.0))[..., None] * 0.45)
    brass_w = brass_w * (1 - verd[..., None] * 0.8) + col('#4f8a72') * verd[..., None] * 0.8
    brass_w = brass_w + col('#f2d39a') * scr[..., None] * 0.4
    alb = np.where(isb[..., None], brass_w, alb)
    metal = np.where(isb, 1 - verd * 0.9, metal)
    rough = np.where(isb, np.clip(rough + blot * 0.3 + verd * 0.5 - scr * 0.2, 0, 1), rough)
    dust = np.clip((0.35 + 0.65 * sp.noise(85, 3)) * smooth(60, 250, ly) * 0.45 + recess * 0.25, 0, 1)
    alb = alb * (1 - dust[..., None] * 0.45) + col('#8a7d68') * dust[..., None] * 0.35
    rough = np.clip(rough + dust * 0.3, 0, 1)
    emi = emi * (1 - dust[..., None] * 0.5) * 0.9
    ao = np.clip(1 - np.clip((sp.blur(h, 8) - h) * 7, 0, 1) * 0.8, 0.25, 1)
    # the normal map: the preview's relief (260 a 1024 tile) at this size
    maps = {'albedo': np.clip(alb, 0, 1), 'normal': normal_map(h, 260 * sp.S), 'roughness': np.clip(rough, 0.03, 1),
            'height': np.full((n, n), FLAT_H, np.float32), 'ao': ao, 'emissive': np.clip(emi, 0, 1),
            'metallic': np.clip(metal, 0, 1)}
    # (0.15.665, owner 19:34 with a screenshot "texture is not aligned with the block": the four panels' corner sat in the
    # middle of a block face) The game lays the texture from the world's origin, a tile per 4 m; a block's 2 m faces
    # start 1 m into it. So the panels are moved a quarter tile (1 m) on both axes: one whole panel a block face.
    q = n // 4
    maps = {k: np.roll(np.roll(v, q, 0), q, 1) for k, v in maps.items()}
    return maps, np.roll(np.roll(h, q, 0), q, 1)


def asb_floor(n=1024):
    sp = Space(n); xx, yy = sp.xx, sp.yy
    W = 128  # 8 planks a tile (0.5 m each when a tile is 4 m)
    pl = np.floor(xx / W).astype(int)
    r = np.random.default_rng(91)
    offs = r.random(64) * 1024; lens = 300 + r.random(64) * 400
    seg_y = (yy + offs[pl % 64]) % lens[pl % 64]
    seg = np.floor((yy + offs[pl % 64]) / lens[pl % 64]).astype(int)
    board = pl * 13 + seg
    px = xx % W
    warp = sp.noise(131, 50) * 40 + sp.noise(132, 12) * 6
    o = (board * 97.0) % 400
    ring = np.sin((xx + warp + o) / 7.5 + np.sin((yy + o * 3) / 140) * 2.2)
    fib = sp.aniso(141, 24, 1.3, False)
    pores = smooth(0.66, 0.74, sp.aniso(143, 9, 0.7, False))
    tone = 0.82 + 0.32 * ((board * 0.37) % 1)
    alb = col('#3b2416') * (1 - (0.5 + 0.5 * ring)[..., None]) + col('#6b4529') * (0.5 + 0.5 * ring)[..., None]
    alb = alb * (0.8 + 0.4 * fib[..., None]) * tone[..., None] * (1 - pores[..., None] * 0.4)
    edge = np.minimum(np.minimum(px, W - px), np.minimum(seg_y, lens[pl % 64] - seg_y))
    h = 0.6 + 0.012 * ring + 0.01 * fib - (1 - smooth(0, 4, edge)) * 0.12
    scr, dent = weather_marks(sp, 177, 160, 50)
    h = h - dent * 0.025 - scr * 0.01
    fade = np.clip(sp.noise(181, 70) * 1.8 - 0.6, 0, 1)
    alb = alb * (1 + fade[..., None] * 0.22) + col('#c9b9a0') * scr[..., None] * 0.3
    gap = 1 - smooth(0, 2.5, edge)
    alb = alb * (1 - gap[..., None] * 0.6)
    rough = np.clip(0.5 + fade * 0.2 + gap * 0.3, 0, 1)
    dust = np.clip(gap * 0.5 + sp.noise(185, 6) * 0.15, 0, 1)
    alb = alb * (1 - dust[..., None] * 0.3) + col('#8a7d68') * dust[..., None] * 0.2
    ao = np.clip(1 - np.clip((sp.blur(h, 8) - h) * 7, 0, 1) * 0.8, 0.25, 1)
    return {'albedo': np.clip(alb, 0, 1), 'normal': normal_map(h, 260 * sp.S), 'roughness': rough,
            'height': np.full((n, n), FLAT_H, np.float32), 'ao': ao}, h


if __name__ == '__main__':
    import sys
    if 'wall' in sys.argv[1:] or len(sys.argv) == 1:
        m, _ = asb_wall(); save('asb_wall', m); print('asb_wall')
    if 'floor' in sys.argv[1:] or len(sys.argv) == 1:
        m, _ = asb_floor(); save('asb_floor', m); print('asb_floor')
