# Third round of radio block concepts: game-style materials with depth (a height map lit like the game would), wear and
# glow. Previews only. Seamless 1024 px tiles.
import numpy as np, sys
from PIL import Image
sys.path.insert(0, '/home/claude/flamekit/tools/content/fk_textures')
from mmb import blur, noise, smooth, col
N = 1024
yy, xx = np.mgrid[0:N, 0:N].astype(np.float32)

def fbm(seed, scales=(2, 5, 12, 30, 70), w=(0.08, 0.15, 0.22, 0.25, 0.3)):
    return sum(noise(N, seed + i, s) * k for i, (s, k) in enumerate(zip(scales, w))) / sum(w)

def shade(alb, h, emi, rough, strength=6.0, light=(-0.55, -0.6, 0.58)):
    gx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength * N / 64
    gy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength * N / 64
    nz = 1 / np.sqrt(gx * gx + gy * gy + 1); nx, ny = -gx * nz, -gy * nz
    L = np.array(light); L = L / np.linalg.norm(L)
    ndl = np.clip(nx * L[0] + ny * L[1] + nz * L[2], 0, 1)
    H = L + np.array([0, 0, 1]); H = H / np.linalg.norm(H)
    ndh = np.clip(nx * H[0] + ny * H[1] + nz * H[2], 0, 1)
    spec = ndh ** (8 + (1 - rough) * 80) * (1 - rough) * 0.8
    ao = np.clip(1 - np.clip((blur(h, 10) - h) * 5, 0, 1) * 0.7, 0.3, 1)
    img = alb * (0.28 + 0.85 * ndl[..., None]) * ao[..., None] + spec[..., None] * 0.6
    img += emi + emi.mean(axis=2, keepdims=True) * 0 + blur_rgb(emi, 14) * 0.6
    return np.clip(img, 0, 1)

def blur_rgb(a, s):
    return np.dstack([blur(a[..., i], s) for i in range(3)])

def cells(cw, ch, stagger=0):
    off = (np.floor(yy / ch) % 2) * stagger
    bx = (xx + off) % cw; by = yy % ch
    return bx - cw / 2, by - ch / 2, np.floor((xx + off) / cw), np.floor(yy / ch)

def bevel(d, w):
    return smooth(0, w, d)

# H: Ancient Resonator - sandstone blocks of the Ancients; each big block a recessed round speaker of carved rings with
# fine holes, turquoise shroud-light running in carved channels between the blocks
def concept_h():
    f = fbm(101); f2 = fbm(111, (3, 8, 20), (0.3, 0.3, 0.4))
    lx, ly, cx, cy = cells(512, 512)
    ex = 256 - abs(lx); ey = 256 - abs(ly); e = np.minimum(ex, ey)
    h = 0.55 + 0.1 * f2 - (1 - bevel(e, 22)) * 0.35
    chip = (fbm(121, (4, 10), (0.5, 0.5)) > 0.62) & (e < 40)
    h = np.where(chip, h - 0.12 * (1 - e / 40), h)
    stone = col('#b59a74') * (0.75 + 0.35 * f[..., None]) * (0.9 + 0.15 * f2[..., None])
    r = np.sqrt(lx * lx + ly * ly)
    dish = r < 170
    h = np.where(dish, h - 0.18 * (1 - (r / 170) ** 2) - 0.04, h)
    rings = dish & (np.sin(r / 170 * np.pi * 7) > 0.55)
    h = np.where(rings, h + 0.05, h)
    rim = (r >= 170) & (r < 196)
    h = np.where(rim, h + 0.08 * np.sin((r - 170) / 26 * np.pi), h)
    holes = dish & ~rings & (r > 30) & ((((xx % 14) - 7) ** 2 + ((yy % 14) - 7) ** 2) < 12)
    h = np.where(holes, h - 0.08, h)
    alb = stone.copy()
    alb = np.where(dish[..., None], alb * 0.75, alb)
    core = r < 30
    alb = np.where(core[..., None], col('#4fe3e0') * 0.6, alb)
    channel = (e < 9)
    h = np.where(channel, 0.12, h)
    alb = np.where(channel[..., None], col('#1c5b5a'), alb)
    holesglow = holes * np.clip(1 - r / 170, 0, 1)
    emi = col('#3fe0da') * (channel * (0.65 + 0.35 * np.sin(yy / 40 + xx / 60)))[..., None] * 0.9
    emi += col('#3fe0da') * (holesglow[..., None] * 0.8 + core[..., None] * 1.0)
    dirt = np.clip((blur(h, 6) - h) * 6, 0, 1)
    alb = alb * (1 - dirt[..., None] * 0.4)
    return alb, h, emi, np.full((N, N), 0.85, np.float32)

# I: Walnut and Brass Speaker - walnut planks framing a perforated brass speaker plate (hex holes, worn polish),
# small blue resonance gems in brass settings at the corners
def concept_i():
    f = fbm(201)
    lx, ly, cx, cy = cells(512, 512)
    ax, ay = abs(lx), abs(ly)
    n1 = noise(N, 211, 2); n2 = noise(N, 212, 60)
    # straight grain along the planks: horizontal planks top and bottom, vertical at the sides
    along = np.where(ax > ay, xx, yy)
    grain = 0.5 + 0.5 * np.sin((along / 512 * 90 + n2 * 3) * np.pi + n1 * 1.2)
    grain = 0.6 * grain + 0.4 * noise(N, 213, 1.2)
    wood = col('#5a3520') * (0.55 + 0.45 * grain[..., None]) * (0.85 + 0.3 * f[..., None])
    plank = np.minimum(256 - ax, 256 - ay)
    h = 0.6 + 0.05 * grain - (1 - bevel(plank, 10)) * 0.3
    plate = (ax < 190) & (ay < 190)
    pe = np.minimum(190 - ax, 190 - ay)
    h = np.where(plate, 0.5 + 0.04 * f, h)
    # hex perforation
    s = 13.0
    q = (xx * 0.57735 * 2) / s; rr = (yy - xx * 0.57735 * 0) / s
    gx = xx / s; gy = (yy + (np.floor(xx / s) % 2) * s / 2) / s
    hx = (gx % 1) - 0.5; hy = (gy % 1) - 0.5
    hole = plate & (pe > 14) & (hx * hx + hy * hy < 0.12)
    h = np.where(hole, 0.28, h)
    brass = col('#c79a4a') * (0.7 + 0.4 * f[..., None])
    wear = np.clip(noise(N, 221, 8) * 1.4 - 0.2, 0, 1)
    brass = brass * (0.75 + 0.35 * wear[..., None]) + col('#4a6b4a') * (1 - wear[..., None]) * 0.12
    alb = np.where(plate[..., None], brass, wood)
    alb = np.where(hole[..., None], col('#0d1430'), alb)
    gl = np.clip(1 - np.sqrt(lx * lx + ly * ly) / 230, 0, 1)
    emi = col('#5aa8ff') * (hole * gl)[..., None] * 0.75
    rim = plate & (pe < 14)
    h = np.where(rim, 0.56 + 0.04 * np.sin(pe / 14 * np.pi), h)
    # corner gems
    for sx in (-1, 1):
        for sy in (-1, 1):
            dx = lx - sx * 223; dy = ly - sy * 223; d = np.sqrt(dx * dx + dy * dy)
            setting = d < 22; gem = d < 13
            h = np.where(setting, 0.7 - d / 120, h); h = np.where(gem, 0.78 - d / 60, h)
            alb = np.where(setting[..., None], brass, alb)
            alb = np.where(gem[..., None], col('#4fa0ff') * (0.6 + 0.4 * (1 - d / 13))[..., None], alb)
            emi = emi + col('#6ab8ff') * (gem * (1 - d / 13))[..., None] * 1.2
    rough = np.where(plate, 0.35, 0.7).astype(np.float32)
    return alb, h, emi, rough

# J: Runic Circuit Slate - dark slate slabs carved with runic circuitry: traces, bends and nodes like a magic radio's
# wiring, glowing violet-blue; crystal nodes at the junctions
def concept_j():
    f = fbm(301)
    lx, ly, cx, cy = cells(512, 256, stagger=256)
    e = np.minimum(256 - abs(lx), 128 - abs(ly))
    h = 0.6 + 0.08 * fbm(311, (3, 9), (0.5, 0.5)) - (1 - bevel(e, 8)) * 0.3
    alb = col('#3a3d47') * (0.6 + 0.5 * f[..., None])
    rng = np.random.default_rng(13)
    G = 32; gw = N // G
    trace = np.zeros((N, N), bool); nodes = np.zeros((N, N), np.float32)
    gxi = (xx // G).astype(int); gyi = (yy // G).astype(int)
    # random walks on a 32 px grid (wrapping), drawn as 6 px carved traces with 45-degree corners
    segs = []
    for k in range(26):
        x, y = rng.integers(0, gw), rng.integers(0, gw)
        d = rng.integers(0, 4); pts = [(x, y)]
        for st in range(rng.integers(5, 12)):
            if rng.random() < 0.35: d = (d + rng.choice([1, 3])) % 4
            dx, dy = [(1, 0), (0, 1), (-1, 0), (0, -1)][d]
            x, y = (x + dx) % gw, (y + dy) % gw; pts.append((x, y))
        segs.append(pts)
    for pts in segs:
        for (ax, ay), (bx, by) in zip(pts, pts[1:]):
            ax2, ay2 = ax * G + G / 2, ay * G + G / 2
            bx2, by2 = bx * G + G / 2, by * G + G / 2
            if abs(bx2 - ax2) > G or abs(by2 - ay2) > G:  # wrapped
                continue
            x0, x1 = min(ax2, bx2) - 3, max(ax2, bx2) + 3
            y0, y1 = min(ay2, by2) - 3, max(ay2, by2) + 3
            trace |= (xx >= x0) & (xx <= x1) & (yy >= y0) & (yy <= y1)
        for (px, py) in (pts[0], pts[-1]):
            cxp, cyp = px * G + G / 2, py * G + G / 2
            dx = (xx - cxp + N / 2) % N - N / 2; dy = (yy - cyp + N / 2) % N - N / 2
            nodes = np.maximum(nodes, np.clip(1 - np.sqrt(dx * dx + dy * dy) / 10, 0, 1))
    trace &= e > 10
    h = np.where(trace, h - 0.12, h)
    alb = np.where(trace[..., None], col('#2a1f4a'), alb)
    node = nodes > 0
    h = np.where(node, h + nodes * 0.15, h)
    alb = np.where(node[..., None], col('#8f7bff') * (0.5 + 0.5 * nodes[..., None]), alb)
    pulse = 0.6 + 0.4 * np.sin(xx / 90 + yy / 130)
    emi = col('#7a6bff') * (trace * pulse)[..., None] * 0.8 + col('#a99bff') * nodes[..., None] * 1.3
    return alb, h, emi, np.full((N, N), 0.6, np.float32)

if __name__ == '__main__':
    for name, fn in (('H_ancient_resonator', concept_h), ('I_walnut_brass_speaker', concept_i), ('J_runic_circuit_slate', concept_j)):
        alb, h, emi, rough = fn()
        img = shade(alb, h, emi, rough)
        Image.fromarray((img * 255).astype(np.uint8)).save(f'{name}.png')
        print(name)
