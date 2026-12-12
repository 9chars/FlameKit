# Three concept textures for a "magical radio technology" building block (previews only). Seamless 1024 px tiles.
import numpy as np, sys
from PIL import Image
sys.path.insert(0, '/home/claude/flamekit/tools/content/fk_textures')
from mmb import blur, noise, smooth, col
N = 1024
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)

def wood(seed, dark):
    n1 = noise(N, seed, 3); n2 = noise(N, seed + 1, 40)
    grain = 0.5 + 0.5 * np.sin((yy / N * 60 + n2 * 14) * np.pi * 2 / 4 + n1 * 3)
    base = col('#3a2416') * (1 - grain[..., None] * 0.35) * dark
    return base

def brass(n):
    return col('#b88a3e') * (0.75 + 0.35 * n[..., None])

def lit(alb, emi, glow):
    return np.clip(alb + emi * glow, 0, 1)

def ring_cells(cell, fn):
    # local coordinates within each cell, centred
    lx = (xx % cell) - cell / 2; ly = (yy % cell) - cell / 2
    return fn(lx, ly, np.sqrt(lx * lx + ly * ly), np.arctan2(ly, lx))

def runes(r, ang, r0, r1, count, seed):
    rng = np.random.default_rng(seed)
    band = smooth(r0, r0 + 2, r) * (1 - smooth(r1 - 2, r1, r))
    seg = ((ang + np.pi) / (2 * np.pi) * count)
    k = np.floor(seg).astype(int) % count; f = seg - np.floor(seg)
    pat = rng.integers(0, 16, count)
    u = (r - r0) / (r1 - r0)
    bits = pat[k]
    m = np.zeros_like(r)
    m += ((bits & 1) > 0) * (abs(f - 0.5) < 0.08)
    m += ((bits & 2) > 0) * (abs(u - 0.5) < 0.12) * (abs(f - 0.5) < 0.35)
    m += ((bits & 4) > 0) * (abs(f - u) < 0.09)
    m += ((bits & 8) > 0) * (abs(f - (1 - u)) < 0.09)
    m += (abs(f - 0.5) < 0.04)
    return np.clip(m, 0, 1) * band * (abs(f - 0.5) < 0.42)

# A: Arcane Speaker - wood panel, round brass-rimmed speakers (2x2 per tile), glowing blue cloth weave, rune ring
def concept_a():
    w = wood(11, 1.0); n = noise(N, 3, 6)
    alb = w.copy(); emi = np.zeros_like(alb)
    def f(lx, ly, r, a):
        return r, a
    r, a = ring_cells(N // 2, f)
    grille = r < 150
    weave = (0.5 + 0.5 * np.sin(xx * np.pi / 3)) * (0.5 + 0.5 * np.sin(yy * np.pi / 3))
    cloth = col('#1b2433') * (0.6 + 0.5 * weave[..., None])
    alb = np.where(grille[..., None], cloth, alb)
    glow = np.clip(1 - r / 150, 0, 1) ** 1.2
    emi += np.where(grille[..., None], col('#3fa9ff')[None, None] * glow[..., None] * 0.9 * (0.6 + 0.4 * weave[..., None]), 0)
    rim = (r >= 150) & (r < 175)
    alb = np.where(rim[..., None], brass(n) * (0.8 + 0.4 * np.cos((r - 162) / 13 * np.pi / 2))[..., None], alb)
    ru = runes(r, a, 182, 210, 24, 5)
    ringband = (r >= 178) & (r < 214)
    alb = np.where(ringband[..., None], col('#1a1210')[None, None] * np.ones_like(alb), alb)
    alb = np.where((ru > 0.5)[..., None], col('#9fe3ff'), alb)
    emi += col('#49c2ff') * blur(ru, 2)[..., None] * 1.2
    # rivets
    for ang in np.linspace(0, 2 * np.pi, 8, endpoint=False):
        rx, ry = 225 * np.cos(ang), 225 * np.sin(ang)
        lx = (xx % 512) - 256 - rx; ly = (yy % 512) - 256 - ry
        d = np.sqrt(lx * lx + ly * ly); m = d < 7
        alb = np.where(m[..., None], brass(n) * (1.2 - d[..., None] / 10), alb)
    # brass frame lines between cells
    fr = (np.minimum(xx % 512, 512 - xx % 512) < 6) | (np.minimum(yy % 512, 512 - yy % 512) < 6)
    alb = np.where(fr[..., None], brass(n) * 0.85, alb)
    return alb, emi

# B: Crystal Resonator - slate panel, vertical glowing crystal tubes in brass clamps, sound-wave runes between
def concept_b():
    n = noise(N, 21, 4); n2 = noise(N, 22, 30)
    alb = col('#2a2d33') * (0.7 + 0.4 * n2[..., None]) * (0.9 + 0.2 * n[..., None])
    emi = np.zeros_like(alb)
    tubes = 4; cw = N / tubes
    lx = (xx % cw) - cw / 2
    tube = abs(lx) < 46
    t = 1 - (abs(lx) / 46) ** 2
    facet = 0.5 + 0.5 * np.sign(np.sin((yy / 64 + xx / cw) * np.pi))
    crystal = col('#5ee6d0') * (0.35 + 0.5 * t[..., None]) * (0.85 + 0.15 * facet[..., None])
    alb = np.where(tube[..., None], crystal, alb)
    pulse = 0.55 + 0.45 * np.sin(yy / N * 2 * np.pi * 4)
    emi += np.where(tube[..., None], col('#3ff0d0') * (t * pulse)[..., None] * 0.7, 0)
    emi += col('#3ff0d0') * blur(tube.astype(np.float32), 18)[..., None] * 0.25
    clamp = tube & (abs(((yy % 256) - 128)) < 14)
    clampz = (abs(lx) < 56) & (abs(((yy % 256) - 128)) < 14)
    alb = np.where(clampz[..., None], brass(n) * (1 - abs((yy % 256) - 128)[..., None] / 30), alb)
    emi = np.where(clampz[..., None], 0, emi)
    # sound-wave runes between tubes
    gx = (xx % cw) - cw / 2  # centre between tubes is at |lx| = cw/2
    mid = abs(abs(lx) - cw / 2) < 70
    wave = abs(((xx % cw) - cw / 2) - 0) * 0  # unused
    ph = (xx - (np.floor(xx / cw) + 0.5) * cw - cw / 2)
    s = np.sin(yy / 18) * 22 * (0.5 + 0.5 * np.sin(yy / 90))
    lines = (abs(abs(lx) - cw / 2 - s * 0) < 2.2)
    sw = mid & (abs(((xx + cw / 2) % cw) - cw / 2 - s) < 3)
    alb = np.where(sw[..., None], col('#a8fff0'), alb)
    emi += col('#3ff0d0') * blur(sw.astype(np.float32), 2)[..., None] * 0.9
    return alb, emi

# C: Rune Equalizer - obsidian panel in a brass grid; glowing rune bars of varying height (an equalizer), violet
def concept_c():
    n = noise(N, 31, 5); n2 = noise(N, 32, 50)
    alb = col('#16121c') * (0.7 + 0.5 * n2[..., None])
    emi = np.zeros_like(alb)
    cols_ = 16; cw = N / cols_; rows = 32; rh = N / rows
    ci = np.floor(xx / cw).astype(int); ri = np.floor(yy / rh).astype(int)
    rng = np.random.default_rng(7)
    heights = (8 + 22 * np.abs(np.sin(np.arange(cols_) * 0.9) * 0.6 + rng.random(cols_) * 0.4)).astype(int)
    lit_ = (rows - 1 - ri) < heights[ci]
    cell = (abs((xx % cw) - cw / 2) < cw * 0.36) & (abs((yy % rh) - rh / 2) < rh * 0.36)
    # each lit cell carries a small rune mark (a bar and a slash), picked per cell
    pick = (ci * 7 + ri * 13) % 4
    ux = ((xx % cw) - cw / 2) / (cw * 0.36); uy = ((yy % rh) - rh / 2) / (rh * 0.36)
    mark = np.where(pick == 0, abs(ux) < 0.18, np.where(pick == 1, abs(ux - uy * 0.5) < 0.2,
           np.where(pick == 2, (abs(uy) < 0.3) | (abs(ux) < 0.14), abs(ux + uy * 0.5) < 0.2)))
    on = cell & lit_
    level = (rows - 1 - ri) / rows
    c = col('#6a3cff') * (1 - level[..., None]) + col('#d070ff') * level[..., None]
    alb = np.where(cell[..., None], col('#1e1a26'), alb)
    alb = np.where(on[..., None], c * 0.35, alb)
    alb = np.where((on & mark)[..., None], np.clip(c * 0.8 + 0.1, 0, 1), alb)
    emi += np.where((on & mark)[..., None], c * 0.7, 0) + np.where(on[..., None], c * 0.12, 0) + c * blur(on.astype(np.float32), 8)[..., None] * 0.18
    fr = (np.minimum(xx % (N / 4), N / 4 - xx % (N / 4)) < 5) | (np.minimum(yy % (N / 2), N / 2 - yy % (N / 2)) < 5)
    alb = np.where(fr[..., None], brass(n) * 0.9, alb); emi = np.where(fr[..., None], 0, emi)
    return alb, emi

if __name__ == "__main__":
  for name, fn in (('A_arcane_speaker', concept_a), ('B_crystal_resonator', concept_b), ('C_rune_equalizer', concept_c)):
      alb, emi = fn()
      img = lit(alb, emi, 1.0)
      Image.fromarray((img * 255).astype(np.uint8)).save(f'{name}.png')
      print(name)
