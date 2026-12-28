#!/usr/bin/env python3
# Author: etonedemid
"""The galaxy of the updater's window while it gathers its light, frame beside frame, in levels 0..6.

    art/gathering.py pkgs/entropy-shell/files/usr/share/entropy/desktop/shell/plugins/entropy-update/gather.png

Its sizes stand in Gathering.qml beside the picture, and so does the shape of the arms: a change here is a change there."""
import math
import numpy as np
BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]])

def clouds(n, cells, rng):
    """Smooth noise -1..1 with `cells` hills across."""
    g = rng.random((cells + 2, cells + 2)); p = np.arange(n) / n * cells; i = p.astype(int); f = p - i; f = f * f * (3 - 2 * f)
    a = g[np.ix_(i, i)]; b = g[np.ix_(i, i + 1)]; c = g[np.ix_(i + 1, i)]; d = g[np.ix_(i + 1, i + 1)]; fx, fy = f[None, :], f[:, None]
    return ((a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy) * 2 - 1

def field(n, aspect=.7, rot=-26, b=.27, width=.175, core=.05, ss=4):
    """Light and distance from the core, within the galaxy's own plane."""
    s = n * ss; c = ((np.arange(s) + .5) / s * 2 - 1) * 1.02; x, y = np.meshgrid(c, c); a = math.radians(rot)
    u = x * math.cos(a) - y * math.sin(a); v = (x * math.sin(a) + y * math.cos(a)) / aspect; r = np.hypot(u, v); t = np.arctan2(v, u)
    out = 1.5 * np.exp(-(r / core) ** 2) + .42 * np.exp(-(r / core / 2.5) ** 2) + .32 * np.exp(-(r / .52) ** 2) + .1 * np.exp(-(r / .85) ** 4)
    for off, gain, far, w in ((0, 1.0, 1, 1), (math.pi, 1.0, 1, 1), (math.pi * .5, .46, .86, 1.2), (math.pi * 1.5, .46, .86, 1.2)):
        d = (t - .6 - off - np.log(np.maximum(r, 1e-3)) / b + math.pi) % (2 * math.pi) - math.pi; d = d * np.maximum(r, .1) / width / w
        # Bright at the inner edge, trailing off outward: the arm of a real one.
        out += gain * (1 - .42 * r) * np.where(d > 0, np.exp(-(d / .62) ** 2), np.exp(-(np.abs(d) / 1.25) ** 1.5)) * np.clip((far - r) / .2, 0, 1) * np.minimum(1, r / core / 2.2)
    out[r > 1.03] = 0
    cut = lambda m: m.reshape(n, ss, n, ss).mean((1, 3))
    return cut(out), cut(r)

def full(n, seed=5):
    v, r = field(n); rng = np.random.default_rng(seed); grain = rng.random((n, n)); yy, xx = np.indices((n, n))
    body = np.clip(r / .2, 0, 1)                                      # the core stays clean
    v = v * (1 + body * (.34 * clouds(n, 18, rng) + .26 * clouds(n, 41, rng)))
    q = np.where(v > .7, .7 + (v - .7) * .72, v) * 5.7 - .22 + ((BAYER[yy % 4, xx % 4] + .5) / 16 - .5) * 1.05 + (grain - .5) * .7 * body * (v > .06)
    g = np.clip(np.round(q), 0, 6)
    births = (grain > .972) & (v > .34) & (r > .2); g[births] = np.maximum(g[births], 5 + (rng.random((n, n))[births] > .5))
    return g.astype(np.uint8), v, r, grain

def frames(n, count):
    """count pictures: nothing but the core and a ghost of the arms at first, everything at last."""
    g, v, r, grain = full(n); out = []
    ghost = np.where(g > 0, ((v > .26) & (grain > .42)) * 1 + ((v > .62) & (grain > .62)) * 1, 0)
    for f in range(count):
        share = f / (count - 1); front = .07 + share * 1.13 - r + (grain - .5) * .22
        seam = (front > 0) & (front < .05) & (v > .3) & (share < 1)
        out.append(np.where(front > 0, np.where(seam, np.minimum(6, g + 1), g), np.minimum(ghost, g)).astype(np.uint8))
    out[-1] = g
    return out

def strip(n=170):
    """The frames side by side, cut to what is drawn, a gray of level * 40 as Hud/shaders/galaxy.frag reads them. As many as fit into 8192."""
    from PIL import Image
    g = full(n)[0]; hw = max(abs(np.nonzero(g.any(0))[0] - n / 2 + .5)) + .5; hh = max(abs(np.nonzero(g.any(1))[0] - n / 2 + .5)) + .5
    w, h = int(hw * 2), int(hh * 2); x, y = (n - w) // 2, (n - h) // 2; count = 8192 // w
    a = np.concatenate([f[y:y + h, x:x + w] for f in frames(n, count)], 1); print(f"{count} frames of {w} x {h} squares; half of the whole is {n / 2:g}")
    return Image.merge("LA", (Image.fromarray(a * 40), Image.fromarray((a > 0).astype(np.uint8) * 255)))

if __name__ == "__main__":
    import sys
    strip().save(sys.argv[1], optimize=True)
