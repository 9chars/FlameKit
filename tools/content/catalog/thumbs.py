# Every placeable object's picture as a small WEBP (premultiplied BC7 icons over the page's tile colour).
import ctypes, glob, os, io, base64, json, numpy as np
from PIL import Image
lib = ctypes.CDLL('/tmp/kfc/libbcx.so')
def dec(path):
    b = os.path.basename(path); parts = b.split('.'); w = int(parts[-3]); fmt = parts[-2]
    data = open(path, 'rb').read()
    if fmt == '91':
        out = np.zeros((w, w, 4), np.uint8)
        buf = ctypes.create_string_buffer(data)
        for by in range(w // 4):
            for bx in range(w // 4):
                off = (by * (w // 4) + bx) * 16
                lib.dec7(ctypes.byref(buf, off), out[by * 4:, bx * 4:].ctypes.data_as(ctypes.c_void_p), w)
        return out
    return np.frombuffer(data, np.uint8)[:w * w * 4].reshape(w, w, 4)
bg = np.array([52, 55, 68], np.float32)
res = {}
for d in ('/tmp/ic/icons2', '/tmp/ic3/icons3', '/tmp/ic5x/ic5'):
    for f in glob.glob(d + '/*.bin'):
        name = os.path.basename(f).split('.')[0]
        a = dec(f).astype(np.float32)
        rgb = a[..., :3] + bg * (1 - a[..., 3:4] / 255.0)
        im = Image.fromarray(np.clip(rgb, 0, 255).astype(np.uint8)).resize((128, 128), Image.LANCZOS)
        bio = io.BytesIO(); im.save(bio, 'WEBP', quality=72, method=4)
        res[name] = base64.b64encode(bio.getvalue()).decode()
json.dump(res, open('/home/claude/catalog/thumbs.json', 'w'))
print(len(res), sum(len(v) for v in res.values()) / 1e6, 'MB')
