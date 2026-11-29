# bleed.py (2026-11-29, owner 09:14): gives every fully see-through pixel (alpha 0) the colour of the nearest visible
# pixel, so the game's smaller picture levels (and BC7 blocks) no longer mix black into the icon's edge. No visible pixel
# changes: alpha and every pixel with alpha > 0 stay as they are.
import sys
import numpy as np
from PIL import Image
from scipy import ndimage
src, dst = sys.argv[1], sys.argv[2]
a = np.array(Image.open(src).convert('RGBA'))
seen = a[..., 3] > 0
_, (iy, ix) = ndimage.distance_transform_edt(~seen, return_indices=True)
out = a.copy()
out[~seen, :3] = a[iy[~seen], ix[~seen], :3]
assert (out[seen] == a[seen]).all() and (out[..., 3] == a[..., 3]).all()
Image.fromarray(out, 'RGBA').save(dst)
