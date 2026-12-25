# SPDX-License-Identifier: MIT
# Packs the renders for the panel: the console (light, glow), the dial's lit tube, nine robots and nine cards.
# python3 tools/art/bake.py RENDERS OUT   (Pillow, NumPy). robots.py says how to make the renders.
import sys
import numpy as np
from PIL import Image
src, out = sys.argv[1:]
VOICES = "intergalactic clockwork classic crystal glass droid planet circuit daft".split()

def grain(h, w):
    """Even noise in 0..1 without low frequencies: no pattern appears when a host shrinks the panel."""
    a = np.random.default_rng(16).random((h, w))
    for _ in range(3):
        soft = sum(np.roll(a, (y, x), (0, 1)) for y in (-1, 0, 1) for x in (-1, 0, 1)) / 9
        a = np.argsort(np.argsort((a - soft).ravel())).reshape(h, w) / (h * w)
    return a

def gray(name, box=None):
    im = Image.open(f"{src}/console/{name}.png").convert("L").resize((780, 285), Image.LANCZOS)
    a = np.asarray(im.crop(box) if box else im, float)
    # Half a step of the SP-16's 16-bit screen, so its dark gradients stay smooth.
    return np.clip(a + (grain(*a.shape) - .5) * 6 * (a > 2), 0, 255).round().astype("u1").tobytes()

def rgb565(im):
    a = np.asarray(im, float)
    t = grain(*a.shape[:2])[..., None]
    q = np.array([31, 63, 31])
    v = np.minimum(np.floor(a / 255 * q + t), q).astype("u2")
    return (v[..., 0] << 11 | v[..., 1] << 5 | v[..., 2]).astype("<u2").tobytes()

robots = [Image.open(f"{src}/robots/{n}.png").convert("RGB") for n in VOICES]
with open(out, "wb") as f:
    f.write(gray("base") + gray("frames"))
    f.write(gray("ring", (280 - 25, 260 - 25, 280 + 25, 260 + 25)))
    for im in robots:
        f.write(rgb565(im.resize((213, 282), Image.LANCZOS).crop((13, 27, 199, 247))))
    for im in robots:  # 148 x 96: the whole head, without the neck
        f.write(rgb565(im.crop((22, 192, 794, 693)).resize((148, 96), Image.LANCZOS)))
    print(f.tell(), "bytes")
