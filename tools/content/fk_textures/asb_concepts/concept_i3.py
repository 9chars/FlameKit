# I, realistic: walnut frame (mitred corners, long fine grain, pores, varnish wear), a punched brass grille (round holes
# with depth, speaker cloth behind lit soft blue), a raised brass bezel with slotted screws, faceted blue gems in brass
# settings. Lit with metal / non-metal shading. Preview only. Seamless 1024 px (2 x 2 panels of 512).
import numpy as np, sys
from PIL import Image
sys.path.insert(0, '/home/claude/flamekit/tools/content/fk_textures')
from mmb import blur, noise, smooth, col
N = 1024
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)
rng = np.random.default_rng(5)

def blur_rgb(a, s): return np.dstack([blur(a[..., i], s) for i in range(3)])

def aniso(seed, s_along, s_across, along_x):
    # smooth noise stretched along the grain (an anisotropic gaussian filter in the frequency domain)
    z = np.random.default_rng(seed).normal(size=(N, N)).astype(np.float32)
    fx = np.fft.fftfreq(N)[None, :]; fy = np.fft.fftfreq(N)[:, None]
    sx, sy = (s_along, s_across) if along_x else (s_across, s_along)
    f = np.exp(-2 * np.pi ** 2 * (sx * sx * fx * fx + sy * sy * fy * fy))
    r = np.fft.ifft2(np.fft.fft2(z) * f).real
    return ((r - r.min()) / (r.max() - r.min())).astype(np.float32)

lx = (xx % 512) - 256; ly = (yy % 512) - 256
ax, ay = np.abs(lx), np.abs(ly)
pid = (np.floor(xx / 512) + 2 * np.floor(yy / 512)).astype(int)

# --- walnut frame: 4 boards per panel, mitred at the corners (a board is the top/bottom one where |y| > |x|)
horiz = ay >= ax
board = np.where(horiz, np.where(ly < 0, 0, 1), np.where(lx < 0, 2, 3)) + pid * 4
along = np.where(horiz, xx, yy); across = np.where(horiz, yy, xx)
warp = noise(N, 31, 50) * 40 + noise(N, 32, 12) * 6
off = (board * 97.0) % 400
ring = np.sin((across + warp + off) / 7.5 + np.sin((along + off * 3) / 140) * 2.2)
fib = np.where(horiz, aniso(41, 24, 1.3, True), aniso(42, 24, 1.3, False))
pore = np.where(horiz, aniso(43, 9, 0.7, True), aniso(44, 9, 0.7, False))
pores = smooth(0.66, 0.74, pore)
tone = 0.85 + 0.3 * ((board * 0.37) % 1)  # each board its own shade
wood = (col('#3b2416') * (1 - (0.5 + 0.5 * ring)[..., None]) + col('#6b4529') * (0.5 + 0.5 * ring)[..., None])
wood = wood * (0.8 + 0.4 * fib[..., None]) * tone[..., None]
wood = wood * (1 - pores[..., None] * 0.4)
fe = np.minimum(256 - ax, 256 - ay)          # to the panel edge
miter = np.abs(ax - ay) * 0.7071               # to the mitre joint
h = 0.62 + 0.012 * ring + 0.01 * fib
h -= (1 - smooth(0, 7, fe)) * 0.12             # rounded outer edge
h -= (1 - smooth(0, 1.6, miter)) * 0.05 * (fe > 3)  # the joint line
rough = np.full((N, N), 0.42, np.float32)
wearv = np.clip(noise(N, 51, 20) * 1.6 - 0.5, 0, 1) * (1 - smooth(0, 30, fe))
rough += wearv * 0.35
alb = wood * (1 + wearv[..., None] * 0.25)
metal = np.zeros((N, N), np.float32)

# --- brass bezel (raised) and the punched grille
B = 196
plate = (ax < B) & (ay < B)
pe = np.minimum(B - ax, B - ay)
bez = plate & (pe < 20)
gr = plate & (pe >= 20)
tarn = noise(N, 61, 25); smudge = noise(N, 62, 6)
brass = col('#d2a24c') * (0.8 + 0.3 * tarn[..., None]) * (0.93 + 0.12 * smudge[..., None])
brass = brass * (1 - (1 - tarn[..., None]) * 0.15) + col('#4a4630') * (1 - tarn[..., None]) ** 3 * 0.12
h = np.where(bez, 0.66 + 0.04 * np.sin(np.clip(pe / 20, 0, 1) * np.pi), h)
h = np.where(gr, 0.56, h)
# round holes, staggered rows, 11 px pitch
P = 11.0
row = np.floor(yy / (P * 0.866))
hx = ((xx + (row % 2) * P / 2) % P) - P / 2; hy = (yy % (P * 0.866)) - P * 0.866 / 2
hr = np.sqrt(hx * hx + hy * hy)
inner = (gr & (pe > 28)).astype(np.float32)
hole_t = (1 - smooth(3.0, 4.2, hr)) * inner  # soft-edged round hole
hole = hole_t > 0.5
h = h - hole_t * 0.12 - smooth(3.6, 5.0, hr) * (1 - smooth(5.0, 5.4, hr)) * inner * 0.0
alb = np.where(plate[..., None], brass, alb)
metal = np.where(plate, 1.0, metal)
rough = np.where(plate, 0.28 + 0.25 * (1 - tarn), rough)
rd = np.sqrt(lx * lx + ly * ly)
glow = np.clip(1 - rd / 260, 0, 1) ** 1.3
cloth = col('#141a26') * (0.75 + 0.25 * np.sin(xx * 2.1)[..., None] * np.sin(yy * 2.1)[..., None])
alb = alb * (1 - hole_t[..., None]) + cloth * hole_t[..., None]
metal = metal * (1 - hole_t); rough = rough * (1 - hole_t) + 0.9 * hole_t
emi = col('#4d9cff') * (hole_t * glow)[..., None] * 0.75
# grime in the bezel's inner corner and around the holes
grime = (1 - smooth(18, 26, pe)) * smooth(14, 20, pe)
alb = alb * (1 - grime[..., None] * 0.35)

# --- slotted screws on the bezel: 3 per side
for t in (-120, 0, 120):
    for (sx, sy) in ((t, -186), (t, 186), (-186, t), (186, t)):
        dx = lx - sx; dy = ly - sy; d = np.sqrt(dx * dx + dy * dy)
        head = d < 6.5
        ang = rng.random() * np.pi
        slot = head & (np.abs(dx * np.sin(ang) - dy * np.cos(ang)) < 1.1)
        h = np.where(head, 0.71 + 0.03 * (1 - (d / 6.5) ** 2), h); h = np.where(slot, 0.68, h)
        alb = np.where(head[..., None], col('#8d6a32') * (0.9 + 0.2 * tarn[..., None]), alb)

# --- faceted gems in brass settings at the frame corners
for sx in (-1, 1):
    for sy in (-1, 1):
        dx = lx - sx * 226; dy = ly - sy * 226; d = np.sqrt(dx * dx + dy * dy); a = np.arctan2(dy, dx)
        setting = d < 21; gem = d < 13
        prong = setting & ~gem & (np.cos(a * 4) > 0.85)
        h = np.where(setting, 0.7 - d / 300, h); h = np.where(prong, 0.76, h)
        alb = np.where(setting[..., None], brass, alb); metal = np.where(setting, 1.0, metal); rough = np.where(setting, 0.3, rough)
        fac = np.floor((a + np.pi) / (2 * np.pi) * 8)
        dome = np.sqrt(np.clip(1 - (d / 13) ** 2, 0, 1))
        hg = 0.72 + 0.07 * dome * (0.85 + 0.15 * np.cos(fac * 1.3)) + 0.02 * (d < 6)
        h = np.where(gem, hg, h)
        gc = col('#1d4fb0') * (0.55 + 0.45 * (fac % 2)[..., None] * 0.6 + 0.3 * dome[..., None])
        alb = np.where(gem[..., None], gc, alb); metal = np.where(gem, 0, metal); rough = np.where(gem, 0.05, rough)
        emi = emi + col('#5aa8ff') * (gem * (0.35 + 0.65 * (1 - d / 13)))[..., None] * 0.7

# --- weathering (owner 19:10 "a bit weathered look so it doesnt look so perfect and clean")
wr = np.random.default_rng(77)
# scratches: thin random strokes, more on the wood, a few on the brass
scr = np.zeros((N, N), np.float32)
for k in range(140):
    x0, y0 = wr.random() * N, wr.random() * N
    ang = wr.normal(0, 0.5) + (0 if wr.random() < 0.5 else np.pi / 2)
    L_ = 20 + wr.random() * 90; w_ = 0.6 + wr.random() * 0.8
    dx = (xx - x0 + N / 2) % N - N / 2; dy = (yy - y0 + N / 2) % N - N / 2
    t = dx * np.cos(ang) + dy * np.sin(ang); d = np.abs(-dx * np.sin(ang) + dy * np.cos(ang))
    m = (np.abs(t) < L_ / 2) & (d < w_ + 1)
    scr = np.maximum(scr, m * np.clip(1 - d / (w_ + 1), 0, 1) * (0.4 + 0.6 * wr.random()) * np.clip(1 - np.abs(t) / (L_ / 2), 0, 1) ** 0.3)
# dents: soft shallow dips
dent = np.zeros((N, N), np.float32)
for k in range(40):
    x0, y0 = wr.random() * N, wr.random() * N; r0 = 4 + wr.random() * 14
    dx = (xx - x0 + N / 2) % N - N / 2; dy = (yy - y0 + N / 2) % N - N / 2
    dent = np.maximum(dent, np.clip(1 - (dx * dx + dy * dy) / (r0 * r0), 0, 1) * (0.5 + 0.5 * wr.random()))
scr = scr * np.where(gr, 0.3, 1.0)
h = h - dent * 0.025 - scr * 0.01
isw = (metal < 0.5) & ~plate
# wood: sun-faded patches, chipped varnish at the outer edges (bare lighter wood, rougher), dirt in the grain
fade = np.clip(noise(N, 81, 70) * 1.8 - 0.6, 0, 1)
chipv = smooth(0.6, 0.7, noise(N, 82, 3)) * (1 - smooth(4, 11, fe)) * isw
wood_w = alb * (1 + fade[..., None] * 0.22)
wood_w = wood_w * (1 - chipv[..., None]) + col('#6e5036') * (0.8 + 0.3 * fib[..., None]) * chipv[..., None]
wood_w = wood_w * (1 - pores[..., None] * 0.25)
wood_w = wood_w + col('#c9b9a0') * scr[..., None] * 0.35
alb = np.where(isw[..., None], wood_w, alb)
rough = np.where(isw, np.clip(rough + 0.15 + fade * 0.2 + chipv * 0.3, 0, 1), rough)
# brass: darker tarnish blotches, verdigris in recesses (inner bezel corner, around screws and holes), bright scratches
recess = np.clip((blur(h, 5) - h) * 25, 0, 1)
blot = np.clip(noise(N, 83, 18) * 2 - 0.8, 0, 1)
isb = metal > 0.5
verd = np.clip(recess * 2.0 + blot * 0.25, 0, 1) * np.clip(noise(N, 84, 6) * 1.6 - 0.1, 0, 1) * (1 - hole_t)
brass_w = alb * (1 - (blot * np.where(gr, 0.35, 1.0))[..., None] * 0.45)
brass_w = brass_w * (1 - verd[..., None] * 0.8) + col('#4f8a72') * verd[..., None] * 0.8
brass_w = brass_w + col('#f2d39a') * scr[..., None] * 0.4
alb = np.where(isb[..., None], brass_w, alb)
metal = np.where(isb, 1 - verd * 0.9, metal)
rough = np.where(isb, np.clip(rough + blot * 0.3 + verd * 0.5 - scr * 0.2, 0, 1), rough)
# dust: settles on the lower part of each panel and in the grille's lower rows; dims the glow a little there
dust = (0.35 + 0.65 * noise(N, 85, 3)) * smooth(60, 250, ly) * 0.45 + recess * 0.25
dust = np.clip(dust, 0, 1)
alb = alb * (1 - dust[..., None] * 0.45) + col('#8a7d68') * dust[..., None] * 0.35
emi = emi * (1 - dust[..., None] * 0.5)
# gems: scuffed, a little less bright
emi = emi * 0.9

# --- lighting: normal from height, a key light, a sky fill, metal reflections tinted by albedo
s = 260.0
gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * s
gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * s
nz = 1 / np.sqrt(gx * gx + gy * gy + 1); nx, ny = -gx * nz, -gy * nz
L = np.array([-0.5, -0.62, 0.6]); L /= np.linalg.norm(L)
ndl = np.clip(nx * L[0] + ny * L[1] + nz * L[2], 0, 1)
Hh = L + np.array([0, 0, 1.0]); Hh /= np.linalg.norm(Hh)
ndh = np.clip(nx * Hh[0] + ny * Hh[1] + nz * Hh[2], 0, 1)
power = 2 / np.maximum(rough, 0.04) ** 2
spec = ndh ** power * (power + 2) / 40
ao = np.clip(1 - np.clip((blur(h, 8) - h) * 7, 0, 1) * 0.8, 0.25, 1)
sky = 0.5 + 0.5 * (-ny)  # an environment: brighter above
diffuse = alb * (1 - metal[..., None]) * (0.22 + 0.9 * ndl[..., None]) * ao[..., None]
f0 = np.where(metal[..., None] > 0.5, alb, 0.04)
refl = f0 * (spec[..., None] * ndl[..., None] * 2.2 + (0.5 + 0.65 * sky[..., None]) * metal[..., None] * (1 - rough[..., None] * 0.6)) * ao[..., None]
img = diffuse + refl + emi + blur_rgb(emi, 10) * 0.5
img = np.clip(img, 0, 1) ** (1 / 1.05)
Image.fromarray((img * 255).astype(np.uint8)).save('I3_weathered.png')
print('ok')
