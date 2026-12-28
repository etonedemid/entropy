"""What the files beside this one share: numbers as pictures, and a wallpaper taken apart into what it was made of.

All pictures are plain RGB: Qt multiplies by alpha, so nothing may be kept there. `fine` is a number in two bytes.
A star lies in a `fixed` picture as (level * 32, its own beat, anything else).
"""
import numpy as np
from PIL import Image
import wallpapers as w
from wallpapers import W, H, xx, yy

def fine(a):
    """0..1 as two bytes, the large one first."""
    a = np.clip(np.round(np.asarray(a, np.float64) * 65535), 0, 65535).astype(np.uint16)
    return (a >> 8).astype(np.uint8), (a & 255).astype(np.uint8)

def byte(a): return np.clip(np.round(np.asarray(a, np.float64) * 255), 0, 255).astype(np.uint8)

def save(out, name, r, g=None, b=None):
    zero = np.zeros_like(r)
    Image.fromarray(np.dstack([r, zero if g is None else g, zero if b is None else b]).astype(np.uint8), "RGB").save(out / f"{name}.png", optimize=True)

def take_apart(draw):
    """Draws a wallpaper and hands back the picture, every square that was put on it, and the fields it was made of."""
    w.LOG, w.KEPT = [], {}
    idx = draw(); log, kept = w.LOG, w.KEPT; w.LOG = None
    return idx, log, kept

def beats(seed=9): return np.random.default_rng(seed).integers(0, 256, (H, W)).astype(np.uint8)

def rows(n, width=128): return (n + width - 1) // width

def points(out, name, columns, width=128):
    """A list for the shader: each entry has `len(columns)` squares beside each other, three bytes in each."""
    n = len(columns[0][0]); k = len(columns); pic = np.zeros((rows(n, width), width * k, 3), np.uint8)
    at = np.arange(n)
    for c, rgb in enumerate(columns):
        for ch, v in enumerate(rgb): pic[at // width, (at % width) * k + c, ch] = v
    Image.fromarray(pic, "RGB").save(out / f"{name}.png", optimize=True)
    return n
