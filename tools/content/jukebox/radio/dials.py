# Three ideas for the middle of the radio's front (owner 18:14 "that analog tuning box looks a bit goofy").
import numpy as np, math
from PIL import Image, ImageDraw, ImageFilter
exec(open('paint.py').read().split('# the dial between them')[0])  # the speakers, as in paint.py (out = the painted sheet)
base = Image.fromarray(out.clip(0, 255).astype(np.uint8))
cx, cy = 512, 835
def knob(img):  # A: a round brass tuning knob with engraved notches, in the carving's style
    d = ImageDraw.Draw(img)
    d.ellipse([cx - 46, cy - 46, cx + 46, cy + 46], fill=(120, 90, 42))
    d.ellipse([cx - 40, cy - 40, cx + 40, cy + 40], fill=(176, 136, 64))
    d.ellipse([cx - 30, cy - 30, cx + 30, cy + 30], fill=(150, 112, 52))
    for k in range(24):
        a = k * math.pi / 12
        d.line([cx + 31 * math.cos(a), cy + 31 * math.sin(a), cx + 39 * math.cos(a), cy + 39 * math.sin(a)], fill=(96, 70, 32), width=2)
    d.line([cx, cy - 26, cx, cy - 8], fill=(235, 205, 130), width=4)
    return img
def crystal(img):  # B: a glowing blue Ancients crystal in a brass setting, like the game's ancient machines
    glow = Image.new('RGB', img.size, (0, 0, 0)); g = ImageDraw.Draw(glow)
    g.ellipse([cx - 70, cy - 70, cx + 70, cy + 70], fill=(30, 120, 170))
    glow = glow.filter(ImageFilter.GaussianBlur(22))
    img = Image.fromarray(np.clip(np.array(img).astype(np.int16) + np.array(glow).astype(np.int16) * 0.6, 0, 255).astype(np.uint8))
    d = ImageDraw.Draw(img)
    d.ellipse([cx - 38, cy - 38, cx + 38, cy + 38], fill=(150, 112, 52))
    pts = [(cx, cy - 30), (cx + 24, cy), (cx, cy + 30), (cx - 24, cy)]
    d.polygon(pts, fill=(90, 210, 240)); d.polygon([(cx, cy - 30), (cx + 24, cy), (cx, cy)], fill=(170, 240, 255))
    d.polygon([(cx, cy + 30), (cx - 24, cy), (cx, cy)], fill=(40, 140, 190))
    return img
def plain(img):  # C: nothing in the middle: the speakers only, the carving stays
    return img
outs = [(n, f(base.copy())) for n, f in [('A  brass knob', knob), ('B  blue crystal', crystal), ('C  speakers only', plain)]]
sheet = Image.new('RGB', (1024, 3 * 380), (30, 30, 36)); d = ImageDraw.Draw(sheet)
from PIL import ImageFont
fb = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 26)
for i, (n, im) in enumerate(outs):
    sheet.paste(im.crop((0, 660, 1024, 1000)), (0, i * 380 + 36))
    d.text((10, i * 380 + 4), n, font=fb, fill=(255, 220, 120))
sheet.save('/mnt/user-data/outputs/jukebox/radio_repaint_middle_options.png')
for n, im in outs: im.save('albedo_radio_%s.png' % n[0])
