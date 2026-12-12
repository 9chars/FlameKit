# The Juke Box repaint (owner 2026-12-11 18:11 "T7_Ancient_Cupboard_Small might work"): the Ancients' trim sheet's
# double-circle band (the small cupboard's door) as a radio: the circles become cloth speaker grilles in brass rings,
# the bar between them a tuning dial.
import numpy as np, math
from PIL import Image, ImageDraw, ImageFilter, ImageFont
A = np.array(Image.open('albedo.png').convert('RGB')).astype(np.float32)
H, W = A.shape[:2]
out = A.copy()
yy, xx = np.mgrid[0:H, 0:W]
rng = np.random.default_rng(7)
def cloth(h, w):  # a woven speaker cloth: warm brown-gold tweed
    y, x = np.mgrid[0:h, 0:w]
    weave = (np.sin(x * 1.9) * np.sin(y * 1.9) + 1) * 0.5
    noise = rng.normal(0, 1, (h, w))
    noise = np.array(Image.fromarray(((noise + 3) * 40).clip(0, 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(1.2))).astype(np.float32) / 255
    base = np.array([92, 68, 40], np.float32)
    v = 0.70 + 0.22 * weave + 0.25 * (noise - 0.5)
    stripe = 1.0 + 0.10 * np.sin(y * 0.35)  # the cloth's faint horizontal ribs
    return base[None, None, :] * (v * stripe)[..., None]
for cx in (205, 820):
    cy = 835
    d = np.hypot(xx - cx, yy - cy)
    C = cloth(H, W)
    inside = d < 98
    shade = (1 - 0.35 * (d / 98) ** 3)[..., None]  # darker towards the rim (depth)
    out = np.where(inside[..., None], C * shade, out)
    ring = (d >= 98) & (d < 110)  # the brass ring
    t = (d - 98) / 12
    brass = np.array([176, 136, 64], np.float32) * (0.75 + 0.45 * np.sin(t * math.pi))[..., None]
    out = np.where(ring[..., None], brass, out)
    for k in range(12):  # its rivets
        a = k * math.pi / 6
        rx, ry = cx + 104 * math.cos(a), cy + 104 * math.sin(a)
        dd = np.hypot(xx - rx, yy - ry)
        out = np.where((dd < 3.2)[..., None], np.array([235, 205, 130], np.float32), out)
# the dial between them: amber glass in a brass frame, a scale and a red needle
img = Image.fromarray(out.clip(0, 255).astype(np.uint8))
d = ImageDraw.Draw(img)
x0, y0, x1, y1 = 400, 805, 624, 865
d.rounded_rectangle([x0 - 8, y0 - 8, x1 + 8, y1 + 8], 14, fill=(150, 112, 52))
d.rounded_rectangle([x0 - 3, y0 - 3, x1 + 3, y1 + 3], 11, fill=(96, 70, 32))
for y in range(y0, y1):
    t = (y - y0) / (y1 - y0)
    c = (int(214 - 60 * t), int(150 - 50 * t), int(58 - 25 * t))
    d.line([x0, y, x1, y], fill=c)
f = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 11)
for i in range(21):
    x = x0 + 12 + i * (x1 - x0 - 24) / 20
    d.line([x, y0 + 8, x, y0 + (20 if i % 5 == 0 else 14)], fill=(60, 36, 12), width=2)
for i, lab in enumerate(['55', '70', '90', '120', '160']):
    x = x0 + 12 + i * 5 * (x1 - x0 - 24) / 20
    d.text((x, y0 + 32), lab, font=f, fill=(60, 36, 12), anchor='mm')
d.line([x0 + 140, y0 + 4, x0 + 140, y1 - 4], fill=(170, 30, 20), width=3)
img.save('albedo_radio.png')
img.crop((0, 660, 1024, 1000)).save('band_radio.png')
Image.open('band.png').save('band_before.png')
both = Image.new('RGB', (1024, 700), (30, 30, 36)); both.paste(Image.open('band.png'), (0, 0)); both.paste(img.crop((0, 660, 1024, 1000)), (0, 360))
both.save('/mnt/user-data/outputs/jukebox/radio_repaint_preview.png')
