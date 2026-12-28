#!/usr/bin/env python3
"""The EntropyOS mark: a small spiral galaxy on whole pixels.

SMALL is the one-color drawing for 20 px, made by hand. Everything larger is computed: a tilted two-arm spiral as levels
0..6, which RAMP turns into reds. `python3 galaxy.py OUT.png` shows all sizes and the turning frames on one sheet;
`--turning OUT.png` writes the About window's strip (shell/plugins/entropy-about/galaxy.png).
"""
import functools, math, sys
from PIL import Image

RAMP = ["#000000", "#2a0a0c", "#5c1316", "#981010", "#e01414", "#ff6a60", "#ffe8e0"]
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]

def turned(top): return top + [r[::-1] for r in top[::-1]]        # a galaxy looks the same upside down
SMALL = turned("""
....................
....................
........####....#...
......########......
....####....###.....
.#..###......###....
##..##........##....
##.##....##....##...
##.##...#######.##..
##.##..######.##.##.
""".split())
def rgb(h): return tuple(bytes.fromhex(h[1:]))

def light(x, y, turn=0.0, aspect=.8, rot=-30, b=.3, width=.2, core=.105, faint=.45, halo=.16):
    """Brightness 0..1 at x, y in -1..1. `turn` turns the arms within their plane, in radians."""
    a = math.radians(rot); u = x * math.cos(a) - y * math.sin(a); v = (x * math.sin(a) + y * math.cos(a)) / aspect; r = math.hypot(u, v)
    if r > 1.03: return 0
    t = math.atan2(v, u); out = 1.5 * math.exp(-(r / core) ** 2) + halo * math.exp(-(r / .62) ** 4)
    for off, gain, far in ((0, 1.1, 1), (math.pi, 1.1, 1), (math.pi / 2, faint, .75), (math.pi * 1.5, faint, .75)):
        d = (t - .6 - turn - off - math.log(max(r, 1e-3)) / b + math.pi) % (2 * math.pi) - math.pi
        out += gain * (1 - .5 * r) * math.exp(-(d * max(r, .1) / width / (1.1 - .35 * r)) ** 2) * max(0, min(1, (far - r) / .14)) * min(1, r / core / .8)
    return min(1, out)

@functools.lru_cache(None)
def levels(n, turn=0.0, dither=.7, gain=6.4, bias=-.3, ss=5, **k):
    """n rows of n levels, 0 (nothing) to 6 (the core)."""
    k = dict(k); out = []
    for j in range(n):
        row = []
        for i in range(n):
            v = sum(light(((i + (p + .5) / ss) / n * 2 - 1) * 1.02, ((j + (q + .5) / ss) / n * 2 - 1) * 1.02, turn, **k) for q in range(ss) for p in range(ss)) / ss / ss
            row.append(max(0, min(6, round(v * gain + bias + ((BAYER[j % 4][i % 4] + .5) / 16 - .5) * dither))))
        out.append(tuple(row))
    return tuple(out)

def small(n, turn=0.0):
    """Fit for 16 to 32 px: thinner core, no haze, no dither."""
    return levels(n, turn, dither=0, gain=6.6, core=.12 if n > 20 else .15, faint=.3 if n > 20 else 0, halo=0.05, width=.22 if n > 20 else .26, b=.32 if n > 20 else .38, aspect=.86)

def tiny(n=15):
    """One color for places that only take a few squares, such as the shutdown screen."""
    return ["".join("#" if v > 2 else "." for v in row) for row in small(n)]

def stars(n, seed=7):
    """A few lone stars around it, never on it."""
    g = levels(n); out = {}; h = seed
    for _ in range(n * 3):
        h = (h * 1103515245 + 12345) & 0x7fffffff; x = h >> 8; h = (h * 1103515245 + 12345) & 0x7fffffff; y = h >> 8; x %= n; y %= n
        near = any(g[j][i] for j in range(max(0, y - 2), min(n, y + 3)) for i in range(max(0, x - 2), min(n, x + 3)))
        if not near and all(abs(x - a) + abs(y - c) > n / 7 for a, c in out): out[(x, y)] = 5 if len(out) % 3 == 0 else 3
        if len(out) >= n // 10: break
    return out

def picture(n, scale=1, sky=None):
    """An image of n x n squares, `scale` px each. `sky` True adds lone stars."""
    g = small(n) if n <= 32 else levels(n); im = Image.new("RGBA", (n, n))
    for y in range(n):
        for x in range(n):
            if g[y][x]: im.putpixel((x, y), rgb(RAMP[g[y][x]]) + (255,))
    if sky:
        for p, l in stars(n).items(): im.putpixel(p, rgb(RAMP[l]) + (255,))
    return im.resize((n * scale, n * scale), Image.NEAREST)

def frames(n=28, count=16):
    """The arms turning by half a turn, after which they look the same: a strip of gray pictures, level * 40, for the bar."""
    im = Image.new("LA", (n * count, n))
    for f in range(count):
        g = small(n, math.pi * f / count)
        for y in range(n):
            for x in range(n):
                if g[y][x]: im.putpixel((f * n + x, y), (g[y][x] * 40, 255))
    return im

def turning(n=64, count=48):
    """The large galaxy for the About window: `count` pictures of n x n over half a turn, one under another."""
    im = Image.new("RGBA", (n, n * count)); sky = stars(n)
    for f in range(count):
        g = levels(n, math.pi * f / count)
        for y in range(n):
            for x in range(n):
                v = g[y][x] or sky.get((x, y), 0)
                if v: im.putpixel((x, f * n + y), rgb(RAMP[v]) + (255,))
    return im

def one(rows, color="#e01414", scale=1):
    im = Image.new("RGBA", (len(rows[0]), len(rows)))
    for y, r in enumerate(rows):
        for x, c in enumerate(r):
            if c == "#": im.putpixel((x, y), rgb(color) + (255,))
    return im.resize((im.width * scale, im.height * scale), Image.NEAREST)

if __name__ == "__main__":
    if sys.argv[1] == "--turning": sys.exit(turning().save(sys.argv[2], optimize=True))
    sheet = Image.new("RGB", (1330, 900), (4, 2, 2)); at = lambda im, x, y: sheet.paste(im.convert("RGB"), (x, y), im)
    at(picture(64, 8, True), 10, 10); at(picture(48, 6, True), 540, 10); at(picture(32, 9), 850, 10); at(picture(24, 12), 540, 310); at(picture(16, 18), 850, 310)
    at(one(SMALL, scale=14), 10, 540); at(one(tiny(), scale=14), 300, 610)
    for i, im in enumerate((picture(16), one(SMALL), picture(24), picture(32), picture(48), picture(64))): at(im, 1160, 20 + i * 70)
    s = frames(); big = s.resize((s.width * 3, s.height * 3), Image.NEAREST); c = Image.new("RGBA", big.size)
    for y in range(big.height):
        for x in range(big.width):
            l, a = big.getpixel((x, y))
            if a: c.putpixel((x, y), rgb(RAMP[l // 40]) + (255,))
    at(c, 10, 825); sheet.save(sys.argv[1])
