# Four more concept textures for the radio block (previews only). Seamless 1024 px tiles.
import numpy as np, sys
from PIL import Image
sys.path.insert(0, '/home/claude/flamekit/tools/content/fk_textures')
from mmb import blur, noise, smooth, col
from concepts import wood, brass, runes, N, xx, yy

def cellc(cw, ch=None):
    ch = ch or cw
    lx = (xx % cw) - cw / 2; ly = (yy % ch) - ch / 2
    return lx, ly, np.sqrt(lx * lx + ly * ly), np.arctan2(ly, lx)

# D: Broadcast Runestone - carved stone blocks; each carries glowing amber broadcast arcs (a rune of sound going out)
def concept_d():
    n = noise(N, 41, 3); n2 = noise(N, 42, 25)
    bw, bh = 512, 256
    off = (np.floor(yy / bh) % 2) * bw / 2
    bx = (xx + off) % bw; by = yy % bh
    edge = np.minimum(np.minimum(bx, bw - bx), np.minimum(by, bh - by))
    h = smooth(0, 14, edge)
    alb = col('#5b5650') * (0.65 + 0.35 * n2[..., None]) * (0.85 + 0.25 * n[..., None]) * (0.55 + 0.45 * h[..., None])
    lx = bx - bw / 2; ly = by - bh / 2
    r = np.sqrt(lx * lx + ly * ly); a = np.arctan2(ly, lx)
    cone = (abs(a) < 0.62) | (abs(abs(a) - np.pi) < 0.62)
    arcs = np.zeros_like(r)
    for rr in (48, 76, 104):
        arcs = np.maximum(arcs, (abs(r - rr) < 5) * cone)
    eye = ((abs(np.sqrt((lx / 30) ** 2 + (ly / 16) ** 2) - 1) < 0.16)) | (r < 7)
    dot = eye
    m = np.clip(arcs + dot, 0, 1)
    alb = np.where((m > 0)[..., None], col('#ffb347'), alb)
    emi = col('#ff9a2e') * (m[..., None] * 0.9 + blur(m.astype(np.float32), 10)[..., None] * 0.5)
    return alb, emi

# E: Fretwork Cabinet - an old radio cabinet's carved wood grille (gothic arches, scrolls), warm gold light behind
def concept_e():
    w = wood(51, 1.15); n = noise(N, 52, 6)
    cw, ch = 256, 512
    lx, ly, r, a = cellc(cw, ch)
    # an arch window per cell: a rectangle with a pointed top
    inside = (abs(lx) < 90) & (ly > -150) & (ly < 220)
    top = (ly <= -150) & (np.sqrt((abs(lx) + 60) ** 2 + (ly + 150) ** 2) < 150) & (ly > -260)
    win = inside | top
    # tracery inside: a vertical mullion, a circle, two leaves
    q = np.sqrt(lx * lx + (ly + 120) ** 2)
    tr = (abs(lx) < 6) | (abs(q - 45) < 6) | (abs(ly - 60) < 5) | (abs(abs(lx) - 45) < 5) & (ly > 60) | (abs(np.sqrt((abs(lx) - 45) ** 2 + (ly - 140) ** 2) - 22) < 5)
    hole = win & ~tr
    gl = np.clip(1 - np.sqrt(lx * lx * 1.5 + (ly - 150) ** 2) / 320, 0, 1) ** 1.5
    light = col('#ffcf7a') * gl[..., None]
    cloth = col('#3b2a18') * (0.8 + 0.2 * (np.sin(xx * 1.4) * np.sin(yy * 1.4))[..., None])
    alb = np.where(hole[..., None], cloth * 0.6 + light * 0.25, w)
    emi = np.where(hole[..., None], col('#ffb24a') * 0.75 * gl[..., None], 0)
    rim = win & ~hole | (~win & (blur(win.astype(np.float32), 4) > 0.05))
    alb = np.where((rim & ~hole)[..., None], w * 1.35, alb)
    fr = np.minimum(xx % cw, cw - xx % cw) < 5
    alb = np.where(fr[..., None], brass(n) * 0.8, alb)
    return alb, emi

# F: Ember Coil - copper wire windings around glowing ember cores, iron bands with sigils
def concept_f():
    n = noise(N, 61, 4)
    P = 64
    ph = (yy % P) / P
    wx = (xx % 256) - 128  # across a coil column: the wire is round, so it is lit on its middle
    tube = np.cos(np.clip(wx / 105, -1, 1) * np.pi / 2)
    wire = np.sin(np.clip((ph - 0.12) / 0.76, 0, 1) * np.pi)  # one turn of wire per period, round
    shade = 0.25 + 0.75 * wire * (0.55 + 0.45 * tube)
    spec = np.clip(wire - 0.8, 0, 1) * 5 * tube
    alb = col('#a8551f') * shade[..., None] * (0.9 + 0.2 * n[..., None]) + col('#ffd2a0') * spec[..., None] * 0.35
    gap = (ph < 0.12) | (ph > 0.88)
    pulse = (0.55 + 0.45 * np.sin(xx / 256 * 2 * np.pi + yy / 210) ** 2)
    alb = np.where(gap[..., None], col('#3a1206'), alb)
    g = blur(gap.astype(np.float32), 4)
    emi = col('#ff6a1a') * (np.where(gap, 1.0, 0.0) * 1.2 + g * 0.5)[..., None] * pulse[..., None] * (0.5 + 0.5 * tube[..., None])
    band = np.minimum(xx % 256, 256 - xx % 256) < 22
    iron = col('#2c2c30') * (0.8 + 0.3 * n[..., None])
    alb = np.where(band[..., None], iron, alb); emi = np.where(band[..., None], 0, emi)
    lx = (xx % 256); lx = np.where(lx > 128, lx - 256, lx); ly = (yy % 128) - 64
    sig = band & ((abs(np.sqrt(lx * lx + ly * ly) - 12) < 2.5) | ((abs(lx) < 2.5) & (abs(ly) < 20)))
    alb = np.where(sig[..., None], col('#ffb070'), alb)
    emi += col('#ff7a2a') * blur(sig.astype(np.float32), 2)[..., None] * 1.0
    return alb, emi

# G: Starweave - midnight speaker cloth woven fine, with glowing constellation runes and brass corner plates
def concept_g():
    n = noise(N, 71, 2)
    weave = (0.5 + 0.5 * np.sin(xx * np.pi / 2.5 + np.sin(yy * np.pi / 5) * 0.8)) * 0.5 + 0.5 * (0.5 + 0.5 * np.sin(yy * np.pi / 2.5))
    alb = col('#141a33') * (0.7 + 0.5 * weave[..., None]) * (0.9 + 0.2 * n[..., None])
    rng = np.random.default_rng(9)
    pts = rng.random((26, 2)) * N
    extra = rng.random((70, 2)) * N
    star = np.zeros((N, N), np.float32)
    lines = np.zeros((N, N), np.float32)
    def wrapd(ax, ay):
        dx = (xx - ax + N / 2) % N - N / 2; dy = (yy - ay + N / 2) % N - N / 2
        return dx, dy
    for (px, py) in pts:
        dx, dy = wrapd(px, py); d = np.sqrt(dx * dx + dy * dy)
        star = np.maximum(star, np.clip(1 - d / 7, 0, 1))
    order = [(0, 1), (1, 2), (2, 3), (4, 5), (5, 6), (6, 4), (7, 8), (8, 9), (9, 10), (11, 12), (12, 13), (14, 15), (15, 16),
             (16, 17), (18, 19), (19, 20), (21, 22), (22, 23), (23, 24), (24, 25)]
    for i, j in order:
        (ax, ay), (bx, by) = pts[i], pts[j]
        vx, vy = bx - ax, by - ay
        if abs(vx) > N / 2 or abs(vy) > N / 2 or vx * vx + vy * vy > 260 ** 2: continue
        dx, dy = wrapd(ax, ay)
        t = np.clip((dx * vx + dy * vy) / (vx * vx + vy * vy), 0, 1)
        d = np.sqrt((dx - t * vx) ** 2 + (dy - t * vy) ** 2)
        lines = np.maximum(lines, np.clip(1 - d / 2.2, 0, 1) * 0.6)
    for (px, py) in extra:
        dx, dy = wrapd(px, py); d = np.sqrt(dx * dx + dy * dy)
        star = np.maximum(star, np.clip(1 - d / 3.5, 0, 1) * 0.7)
    lines = lines / 0.6 * 0.9
    neb = noise(N, 73, 60) ** 2
    alb = alb + (col('#3a2a7a') * neb[..., None] * 0.35)
    m = np.maximum(star, lines)
    alb = alb * (1 - m[..., None]) + col('#d8e6ff') * m[..., None]
    emi = col('#7fb2ff') * (m[..., None] * 0.9 + blur(star, 8)[..., None] * 1.5)
    cx = np.minimum(xx % 512, 512 - xx % 512); cy = np.minimum(yy % 512, 512 - yy % 512)
    plate = (cx < 46) & (cy < 46) & (cx + cy < 70)
    alb = np.where(plate[..., None], brass(n) * (0.9 + 0.2 * np.sin((cx + cy) / 8))[..., None], alb)
    emi = np.where(plate[..., None], 0, emi)
    return alb, emi

for name, fn in (('D_broadcast_runestone', concept_d), ('E_fretwork_cabinet', concept_e), ('F_ember_coil', concept_f), ('G_starweave', concept_g)):
    alb, emi = fn()
    Image.fromarray((np.clip(alb + emi, 0, 1) * 255).astype(np.uint8)).save(f'{name}.png')
    print(name)
