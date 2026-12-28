#!/usr/bin/env python3
"""Draws the wallpapers: python3 wallpapers.py THEMES [NAME..]. `art/build wallpapers` runs it in the tools' folder.
Every theme gets its own in its own colors, in THEMES/NAME/backgrounds: the six on offer all six of this file, the others the
three that SHOWS names, out of these and of those in others.py. The first is what one sees after the theme is chosen.

Pixel art in the shell's reds, drawn at 960 x 540 and written four times as large, so that a square is 2 x 2 on a
1920 x 1080 screen and 4 x 4 on a 4K one. Eight colors, blue-noise dithering between neighbors, one hand for all.
Black boxes lie on them, so the foot and the corners are never quite black, and each leaves quiet room for windows.
DRAFT=4 writes them at 960 x 540. The first name in ALL is the default wallpaper.
"""
import os, pathlib, sys, time
import numpy as np
from PIL import Image

W, H = 960, 540
SCALE = max(1, 4 // int(os.environ.get("DRAFT", "1")))
# 0 the box, 1 and 2 the night, 3 faint, 4 deep red, 5 hot, 6 the letters' red, 7 pale
RAMPS = {
    "entropy":          "#040202 #14080a #2a0a0c #5c1316 #981010 #e01414 #ff6a60 #ffe8e0",
    "vantablack":       "#000000 #0a0a0a #1c1c1c #3c3c3c #6a6a6a #a4a4a4 #d0d0d0 #ffffff",
    "tokyo-night":      "#0a0a10 #13141c #1f2335 #364070 #4f5fb0 #7aa2f7 #bba6fa #e4e8ff",
    "gruvbox":          "#121110 #1e1c1a #32302f #5a4030 #9a5a2c #d8863f #e6b55c #f2e2bc",
    "everforest":       "#12171a #1c2326 #2d353b #3f5548 #5f7f58 #83b080 #b8cc8a #efe6c6",
    # A light one: ink on paper, so the brightest star is the darkest dot.
    "catppuccin-latte": "#eff1f5 #e2e6ee #cfd5e3 #aab8dc #7f9cec #1e66f5 #8839ef #3c2a78",
    # the other themes, which the picker shows when /etc/entropy/themes names them
    "anduril-bluechip": "#050607 #0b0e14 #131d32 #1f3768 #2a58c0 #3d7bff #a5c0f5 #f6f1e2",
    "catppuccin":       "#101019 #181825 #27263a #453f6b #7a68b8 #89b4fa #f5c2e7 #fdf2fa",
    "ethereal":         "#040816 #0a1026 #161f42 #333d78 #6166b8 #c08fb0 #f2b394 #ffe6d2",
    "hackerman":        "#06060c #0b0c16 #131b26 #1a4438 #23855a #4fe88f #7cf8f7 #eafffb",
    "jade-horse":       "#0a1713 #10201a #1b332a #33584a #558a73 #8bcbb1 #ccd49c #f3f8e8",
    "kanagawa":         "#111116 #1a1a22 #252a3c #3a4668 #5d79ad #7e9cd8 #e6c384 #f5efd4",
    "last-horizon":     "#060606 #0e0c0d #211b1d #4a3d42 #7d6468 #b59790 #d3d2d8 #fafcfb",
    "lumon":            "#0b1216 #111c23 #1b2d40 #2b4c69 #4d86b0 #6fb8e3 #b4e4f6 #f6fdff",
    "matte-black":      "#080808 #111111 #201a14 #4a2a10 #8f4a0c #e68e0d #ffc107 #f9efd8",
    "miasma":           "#121212 #1b1b18 #2b2c23 #474c31 #707a45 #b08a48 #d9bb6c #f1ead0",
    "nord":             "#191c23 #222730 #2e3440 #43516a #5e81ac #88c0d0 #c9dfe6 #f4f7fa",
    "retro-82":         "#020c17 #05182e #0b2b45 #12586a #028391 #e97b3c #faa968 #fbeccb",
    "ristretto":        "#181414 #231c1c #382b2a #5e4038 #9a5c4b #f38d70 #f9cc6c #fbf0e4",
    "solitude":         "#080a0b #0e1113 #1a1f22 #343c40 #5d6367 #939ca1 #cbc2be #f5f4f2",
    "starship":         "#0b0b0d #151518 #25272e #46525f #b05a1e #ff9f0a #ffd8a8 #ffffff",
    # light ones
    "flexoki-light":    "#fffcf0 #f4f0e2 #e5e1d2 #c0c9cb #86a5bf #205ea6 #bc5215 #1c1b1a",
    "lupine":           "#fafafa #eeeef3 #dadef0 #b3bdf0 #7d95f2 #3264eb #b01cc8 #2a1050",
    "rose-pine":        "#faf4ed #f1e8e0 #e5d8d4 #dcbfc0 #d99a98 #b4637a #6f5a9a #2f2a4a",
    "white":            "#ffffff #f4f4f4 #e4e4e4 #c4c4c4 #969696 #5c5c5c #2e2e2e #000000"}
SHOWS = {
    "anduril-bluechip": "sombrero discharge event-horizon", "catppuccin": "pinwheel aurora giant", "ethereal": "giant nebula sea",
    "hackerman": "circuit barred first-light", "jade-horse": "halo aurora web", "kanagawa": "sea veil nebula",
    "last-horizon": "event-horizon eclipse remnant", "lumon": "web circuit sea", "matte-black": "discharge eclipse barred",
    "miasma": "nebula remnant sombrero", "nord": "aurora giant pinwheel", "retro-82": "event-horizon sea giant",
    "ristretto": "barred eclipse orbits", "solitude": "remnant nebula pinwheel", "starship": "eclipse blackout sombrero",
    "flexoki-light": "orbits circuit pinwheel", "lupine": "veil halo loose-tiles", "rose-pine": "loose-tiles web barred",
    "white": "attractor discharge web"}
yy, xx = np.mgrid[:H, :W].astype(np.float32)
corner = np.hypot((xx - W / 2) / (W / 2), (yy - H / 2) / (H / 2))          # 0 in the middle, 1.41 in the corners

def foot(rise=110):
    """0 above, 1 at the bottom edge: where the bar stands."""
    return np.clip((yy - (H - rise)) / (rise - 20), 0, 1)

def bluenoise(n=64, seed=1):
    """Thresholds with no clumps and no pattern (void and cluster)."""
    r = np.random.default_rng(seed); f = np.fft.fftfreq(n)
    kernel = np.exp(-2 * (np.pi * 1.5) ** 2 * (f[None] ** 2 + f[:, None] ** 2))
    blur = lambda m: np.real(np.fft.ifft2(np.fft.fft2(m) * kernel))
    cluster = lambda m: np.argmax(np.where(m, blur(m), -1e9))
    void = lambda m: np.argmin(np.where(m, 1e9, blur(m)))
    on = np.zeros((n, n), bool); on.ravel()[r.choice(n * n, n * n // 10, False)] = True
    while True:
        a = cluster(on); on.ravel()[a] = False; b = void(on); on.ravel()[b] = True
        if a == b: break
    rank = np.zeros(n * n, int); ones = int(on.sum()); m = on.copy()
    for i in range(ones - 1, -1, -1):
        a = cluster(m); m.ravel()[a] = False; rank[a] = i
    m = on.copy()
    for i in range(ones, n * n):
        b = void(m); m.ravel()[b] = True; rank[b] = i
    return (rank.reshape(n, n) + .5) / (n * n)

NOISE = np.tile(bluenoise(), (H // 64 + 1, W // 64 + 1))[:H, :W]

def dither(v, hard=.55):
    """Brightness 0..7 to steps of the ramp: flat where it is near a step, dithered between two."""
    low = np.floor(v); f = np.clip((v - low - .5) / hard + .5, 0, 1)
    return np.clip(low + (f > NOISE), 0, 7).astype(np.int8)

_grid = np.random.default_rng(3).random((64, 64, 64)).astype(np.float32)

def noise(x, y, z=0.0):
    """Smooth value noise, 0..1, one cell to a unit."""
    x, y, z = np.broadcast_arrays(x, y, z)
    ix, iy, iz = (np.floor(a).astype(np.int32) for a in (x, y, z))
    fx, fy, fz = (a - i for a, i in ((x, ix), (y, iy), (z, iz)))
    fx, fy, fz = (f * f * (3 - 2 * f) for f in (fx, fy, fz))
    g = lambda a, b, c: _grid[(ix + a) & 63, (iy + b) & 63, (iz + c) & 63]
    mix = lambda a, b, t: a + (b - a) * t
    return mix(mix(mix(g(0, 0, 0), g(1, 0, 0), fx), mix(g(0, 1, 0), g(1, 1, 0), fx), fy),
               mix(mix(g(0, 0, 1), g(1, 0, 1), fx), mix(g(0, 1, 1), g(1, 1, 1), fx), fy), fz)

def fbm(x, y, z=0.0, octaves=4):
    out, amp, f = 0, .5, 1
    for o in range(octaves):
        out = out + amp * noise(x * f + o * 17.3, y * f + o * 5.1, z * f + o * 9.7); amp *= .5; f *= 2
    return out / (1 - .5 ** octaves)

LOG, KEPT = None, {}                                                   # sky.py takes a picture apart with these to make it move

def keep(**fields):
    if LOG is not None: KEPT.update(fields)

def put(idx, x, y, level, add=False):
    """Single squares: the brighter of the two wins, or with `add` the level is added to what is there."""
    x, y = np.atleast_1d(x), np.atleast_1d(y)
    ok = (x >= 0) & (x < W) & (y >= 0) & (y < H); level = np.broadcast_to(level, ok.shape)[ok]; x, y = x[ok], y[ok]
    if LOG is not None: LOG.append((x, y, level, add))
    idx[y, x] = np.clip(idx[y, x] + level, 0, 7) if add else np.maximum(idx[y, x], level)

def pick(r, weight, n):
    """n squares, chosen as often as `weight` says."""
    c = np.cumsum(weight.ravel().astype(np.float64)); i = np.searchsorted(c, r.random(n) * c[-1])
    return i % weight.shape[1], i // weight.shape[1]

def scatter(idx, r, n, levels, p, weight=None, rows=H - 24):
    """Loose stars."""
    x, y = pick(r, weight, n) if weight is not None else (r.integers(0, W, n), r.integers(0, rows, n))
    put(idx, x, y, r.choice(levels, n, p=p))

def spark(idx, x, y, size):
    """A near star, with the four rays a lens gives it."""
    put(idx, x, y, 7)
    for k in range(1, size + 1):
        level = 6 if k == 1 else 5 if k <= size // 2 + 1 else 3
        for dx, dy in ((k, 0), (-k, 0), (0, k), (0, -k)): put(idx, x + dx, y + dy, level)
    if size > 3:
        for dx, dy in ((1, 1), (-1, 1), (1, -1), (-1, -1)): put(idx, x + dx, y + dy, 4)

# ---------------------------------------------------------------- 0. the galaxy
def galaxy_disk(u, v, edge_at=372.0):
    """What lies in the plane of the disk: its light and the dust before it, without the ball of stars in the middle."""
    R = np.hypot(u, v) + 1e-3; th = np.arctan2(v, u)
    warp = (fbm(u / 80, v / 80, 1.0) - .5) * .62 + (fbm(u / 22, v / 22, 4.0) - .5) * .20   # no arm is a ruled line
    pitch = .46
    phi = th - np.log(R / 40) / pitch + warp
    wrap = lambda a: (a + np.pi / 2) % np.pi - np.pi / 2
    out_of_core = np.clip(1 - np.exp(-(R / 46) ** 4), 0, 1)
    rim = np.clip((edge_at * 1.12 - R) / (edge_at * .45), 0, 1)
    width = 17 + R * .20
    d = wrap(phi) * R * pitch / np.sqrt(1 + pitch ** 2) * 2.6          # squares across the nearest arm
    arm = np.exp(-(d / width) ** 2)
    d2 = wrap(phi - np.pi / 2 - (fbm(u / 90, v / 90, 7.0) - .5) * 2.2) * R * pitch * 2.2
    spur = np.exp(-(d2 / (width * .6)) ** 2) * np.clip((fbm(u / 50, v / 50, 9.0) - .42) * 5, 0, 1)
    lnr = np.log(R); c2, s2 = np.cos(phi * 2), np.sin(phi * 2)
    grain = fbm(c2 * 3 + lnr * 2, s2 * 3, lnr * 11, 5)
    cloud = fbm(u / 9, v / 9, 12.0)
    arms = (arm + .42 * spur) * out_of_core * rim * np.exp(-R / 520) * np.clip(.25 + 1.9 * (cloud - .25), .12, 1.6)
    disk = .50 * np.exp(-R / 140) * np.clip((edge_at * 1.1 - R) / 120, 0, 1) * (.35 + 1.3 * grain)
    disk = disk + .30 * np.exp(-(d / (width * 2.0)) ** 2) * out_of_core * rim * np.exp(-R / 320) * (.4 + 1.2 * grain)
    # dust: a ragged lane on the inner side of each arm, and threads across the disk
    lane = np.exp(-((d - width * (.34 + .55 * fbm(u / 34, v / 34, 41.0))) / (width * .36 + 1)) ** 2)
    lane = lane * np.clip((fbm(c2 * 9, s2 * 9, lnr * 9) - .34) * 3.0, 0, 1)
    threads = np.clip(1 - np.abs(fbm(c2 * 2.2 + lnr, s2 * 2.2, lnr * 16) - .5) * 13, 0, 1)
    dust = np.clip(.82 * lane + .6 * threads * np.clip(arm * 2.0 + spur, 0, 1), 0, .9) * np.clip((R - 20) / 30, 0, 1) * rim
    return R, th, arm, spur, out_of_core, rim, cloud, 1.2 * arms + disk, dust

def galaxy():
    """The mark of the system at full size: two arms, dust in them, a small companion pulling a bridge of stars."""
    r = np.random.default_rng(5)
    cx, cy, lean, flat, edge_at = 584, 258, np.radians(-21), .55, 372.0
    ax = (xx - cx) * np.cos(lean) + (yy - cy) * np.sin(lean); ay = -(xx - cx) * np.sin(lean) + (yy - cy) * np.cos(lean)
    u, v = ax, ay / flat                                              # in the plane of the disk
    R, th, arm, spur, out_of_core, rim, cloud, flatlight, dust = galaxy_disk(u, v, edge_at)
    bulge = 1.9 * np.exp(-(np.hypot(ax, ay / .68) / 25.0) ** 1.25)
    light = flatlight * (1 - dust) + bulge * (1 - .55 * dust)
    level = 7.6 * (1 - np.exp(-1.25 * light))
    mist = fbm(xx / 150, yy / 90, 20.0, 5)
    sky = .12 + 1.05 * np.clip((corner - .55) / .7, 0, 1) * np.clip(mist * 2.1 - .35, .45, 1.1) \
        + 1.0 * foot(120) * np.clip(.55 + mist, 0, 1.1) + 1.6 * np.clip(mist - .52, 0, 1)
    idx = dither(np.maximum(level, sky) + np.minimum(level, sky) * .25); keep(sky=sky)

    # thousands of stars where the light is; a dust lane hides them too
    where = ((arm ** 1.5 + .5 * spur) * out_of_core * rim * np.exp(-R / 260) + .10 * np.exp(-R / 130)) * (1 - dust) ** 1.5
    x, y = pick(r, where, 14000); put(idx, x, y, r.choice([1, 2, 3], 14000, p=[.66, .26, .08]), True)
    x, y = pick(r, where ** 2 * (R < edge_at), 380); put(idx, x, y, r.choice([5, 6, 7], 380, p=[.45, .38, .17]))
    x, y = pick(r, np.exp(-R / 70) * (R > 18), 900); put(idx, x, y, 1, True)
    # young clusters on the crests
    x, y = pick(r, arm ** 6 * out_of_core * rim * np.exp(-R / 260) * (R > 55) * (cloud > .55), 58)
    for k, (a, b) in enumerate(zip(x, y)):
        big = [(1, 1, 6), (2, 0, 5), (-1, 1, 4)] if k % 4 == 0 else []
        for dx, dy, l in [(0, 0, 7), (1, 0, 6), (-1, 0, 5), (0, 1, 5), (0, -1, 6)] + big: put(idx, a + dx, b + dy, l)

    # the companion, and what it has pulled out of the other one
    px, py = 846.0, 112.0
    ex = (xx - px) * np.cos(.7) + (yy - py) * np.sin(.7); ey = -(xx - px) * np.sin(.7) + (yy - py) * np.cos(.7)
    er = np.hypot(ex / 1.25, ey)
    other = 7.7 * np.exp(-(er / 11.0) ** 1.15) + 1.1 * np.exp(-(er / 30) ** 2) * (.5 + fbm(xx / 7, yy / 7, 33.0))
    idx = np.maximum(idx, dither(other)); keep(other=other, turning=len(LOG or ()))
    x, y = pick(r, np.exp(-(er / 22) ** 2), 420); put(idx, x, y, r.choice([1, 2], 420, p=[.75, .25]), True)
    t = r.random(2600) ** .8
    p0, p1, p2 = np.array([px - 10, py + 8]), np.array([786, 100]), np.array([702, 128])
    way = ((1 - t) ** 2)[:, None] * p0 + (2 * t * (1 - t))[:, None] * p1 + (t ** 2)[:, None] * p2
    way += r.standard_normal((2600, 2)) * (3 + 8 * t)[:, None]
    put(idx, way[:, 0].astype(int), way[:, 1].astype(int), r.choice([2, 3, 4], 2600, p=[.58, .3, .12]))

    scatter(idx, r, 1100, [2, 3, 4, 5], [.56, .28, .12, .04])
    scatter(idx, r, 46, [6, 7], [.7, .3])
    for a, b, size in [(176, 118, 5), (352, 72, 3), (90, 388, 3), (884, 402, 4), (286, 452, 2), (520, 40, 2), (914, 250, 2)]:
        spark(idx, a, b, size)
    return idx

# ---------------------------------------------------------------- 1. a black hole in front of the stars
def horizon_gas(wound, rr):
    """How bright the gas of the disk is at an angle and a distance from the hole, before it is cut to .05 to 1.35."""
    streak = fbm(np.cos(wound) * 2.2, np.sin(wound) * 2.2, rr * 1.35, 5); hair = noise(np.cos(wound) * 7, np.sin(wound) * 7, rr * 5.5)
    return (streak - .5) * 2.4 + .62 + (hair - .5) * .55

def horizon(far=26.0, tilt=82.0, roll=-9.0, hx=372, hy=262, f=760.0):
    """Light traced round a black hole (Schwarzschild, its horizon at r = 1): the stars behind are drawn into arcs, and
    the far side of the glowing disk shows over the top and under the bottom."""
    r = np.random.default_rng(2)
    # u = 1/r along a ray against the angle it has swung, one ray for each angle away from the hole
    rays, step = 8000, .012; away = np.linspace(1e-4, np.arctan(np.hypot(W, H) / f), rays)
    u = np.full(rays, 1 / far); du = np.sqrt(1 - 1 / far) / far / np.tan(away)
    steps = int(3.2 * np.pi / step); U = np.zeros((steps, rays), np.float32)
    end = np.full(rays, np.nan); fell = np.zeros(rays, bool); live = np.ones(rays, bool)
    pull = lambda u: -u + 1.5 * u * u
    for s in range(steps):
        U[s] = np.where(live, u, -1)
        k1 = du; l1 = pull(u); k2 = du + step / 2 * l1; l2 = pull(u + step / 2 * k1)
        k3 = du + step / 2 * l2; l3 = pull(u + step / 2 * k2); k4 = du + step * l3; l4 = pull(u + step * k3)
        nu = u + step / 6 * (k1 + 2 * k2 + 2 * k3 + k4); ndu = du + step / 6 * (l1 + 2 * l2 + 2 * l3 + l4)
        gone = live & (nu <= 0); end[gone] = s * step + step * u[gone] / (u[gone] - nu[gone])
        eaten = live & (nu >= 1); fell[eaten] = True
        live = live & ~gone & ~eaten
        u = np.where(live, nu, u); du = np.where(live, ndu, du)
    fell |= live
    # the sky behind, on a sphere: a band of dust and stars
    SW, SH = 3000, 1500
    lon = np.linspace(-np.pi, np.pi, SW, endpoint=False, dtype=np.float32)[None]
    lat = np.linspace(-np.pi / 2, np.pi / 2, SH, dtype=np.float32)[:, None]
    X, Y, Z = np.cos(lat) * np.sin(lon), np.sin(lat) * np.ones_like(lon), -np.cos(lat) * np.cos(lon)
    pole = np.array([.42, .88, .22]); pole /= np.linalg.norm(pole)
    off = X * pole[0] + Y * pole[1] + Z * pole[2]
    n1 = fbm(X * 4, Y * 4, Z * 4, 5); n2 = fbm(X * 11 + 9, Y * 11, Z * 11)
    band = np.exp(-(off / .16) ** 2) * np.clip(n1 * 2.6 - .65, 0, 1.4) * (1 - .8 * np.clip((n2 - .5) * 4, 0, 1) * np.exp(-(off / .07) ** 2))
    sky = (.12 + 2.1 * band + np.clip(n1 - .55, 0, 1)).astype(np.float32)
    area = np.cos(lat) * np.ones_like(lon)
    stars = np.zeros((SH, SW), np.int8)
    for n, levels, p, weight in ((19000, [2, 3, 4, 5], [.52, .3, .13, .05], area),
                                 (22000, [2, 3, 4], [.55, .3, .15], area * np.exp(-(off / .12) ** 2)),
                                 (700, [6, 7], [.65, .35], area)):
        x, y = pick(r, weight, n); np.maximum.at(stars, (y, x), r.choice(levels, n, p=p).astype(np.int8))

    fine = 2                                                          # rays per square and way, then averaged
    Y2, X2 = np.mgrid[:H * fine, :W * fine].astype(np.float64); X2 = (X2 + .5) / fine - hx; Y2 = hy - (Y2 + .5) / fine
    rho = np.hypot(X2, Y2) + 1e-9; ex, ey = X2 / rho, Y2 / rho
    ray = np.clip((np.arctan(rho / f) - away[0]) / (away[-1] - away[0]) * (rays - 1) + .5, 0, rays - 1).astype(np.int32)
    tilt, roll = np.radians(tilt), np.radians(roll)
    n = np.array([np.sin(tilt) * np.sin(roll), np.sin(tilt) * np.cos(roll), np.cos(tilt)])          # the disk's axis
    t1 = np.cross(n, [0, 0, 1.0]); t1 /= np.linalg.norm(t1); t2 = np.cross(n, t1)
    first = np.mod(np.arctan2(-n[2], ex * n[0] + ey * n[1]), np.pi)   # the swing at which a ray first meets the disk's plane
    light = np.zeros(X2.shape); through = np.ones(X2.shape)
    for k in range(3):
        swing = first + k * np.pi
        s = np.clip((swing / step).astype(np.int32), 0, steps - 2); part = swing / step - s
        ua, ub = U[s, ray], U[s + 1, ray]
        ok = (ua > 0) & (ub > 0)
        rad = np.where(ok, 1 / np.maximum(ua + (ub - ua) * part, 1e-6), 1e9)
        hit = ok & (rad > 2.6) & (rad < 13.5)
        if not hit.any(): continue
        rr = rad[hit]; c, sn = np.cos(swing[hit]), np.sin(swing[hit])
        px, py, pz = rr * sn * ex[hit], rr * sn * ey[hit], rr * c
        az = np.arctan2(px * t2[0] + py * t2[1] + pz * t2[2], px * t1[0] + py * t1[1] + pz * t1[2])
        wound = az + 9 / np.sqrt(rr)
        tex = np.clip(horizon_gas(wound, rr), .05, 1.35); keep(**{f"pass{k}": (hit, rr, az)})
        inner = np.clip((rr - 2.6) / .7, 0, 1); outer = np.clip((13.5 - rr) / 5.5, 0, 1)
        toward = -np.sin(az) * t1[2] + np.cos(az) * t2[2]             # the side coming at us shines more
        shine = np.clip((1 + .83 * toward * np.sqrt(1.6 / rr)) ** 2, .28, 2.1)
        light[hit] += through[hit] * 1.75 * (3.2 / np.maximum(rr, 3.2)) ** 1.25 * tex * inner * outer * shine
        through[hit] *= 1 - np.clip(inner * outer * (.35 + tex * .8), 0, .93)
    # where the ray ends up in the sky
    out = ~fell[ray] & np.isfinite(end[ray]); swung = np.where(out, end[ray], 0)
    dx, dy, dz = np.sin(swung) * ex, np.sin(swung) * ey, np.cos(swung)
    sx = ((np.arctan2(dx, -dz) + np.pi) / (2 * np.pi) * SW).astype(np.int32) % SW
    sy = np.clip(((np.arcsin(np.clip(dy, -1, 1)) + np.pi / 2) / np.pi * (SH - 1)).astype(np.int32), 0, SH - 1)
    pool = lambda a: a.reshape(H, fine, W, fine).mean((1, 3))
    level = 7.4 * (1 - np.exp(-1.15 * pool(light))); clear = pool(through)
    behind = pool(np.where(out, sky[sy, sx], 0.0)) + 1.0 * foot() + .9 * np.clip((corner - .6) / .6, 0, 1)
    # the photon ring: a hair of light round the shadow
    shadow = np.tan(np.arcsin(2.598 * np.sqrt(1 - 1 / far) / far)) * f
    ring = 3.0 * np.exp(-((np.hypot(xx + .5 - hx, hy - yy - .5) - shadow - 1.0) / 1.1) ** 2) * np.clip(clear * 1.6 - .6, 0, 1)
    level = np.maximum(level + behind * clear, ring)
    idx = dither(level)
    star = np.where(out, stars[sy, sx], 0)[::fine, ::fine]
    keep(away=away, end=np.where(fell, np.nan, end), sky=sky, stars=stars, seen=(sx[::fine, ::fine], sy[::fine, ::fine], star), shadow=shadow, toward=t2[2],
         level=level, clear=clear)
    return np.where((clear > .6) & (star > idx) & (level < 5), star, idx).astype(np.int8)

# ---------------------------------------------------------------- 2. order comes apart
def loose_tiles():
    """A slab of square tiles, seen from a corner. It holds at one end; at the other it has become stars."""
    r = np.random.default_rng(4)
    TW, TH = 20, 10                                                   # a tile's top: a 2 to 1 diamond
    glow = np.exp(-(((xx - 760) / 260.0) ** 2 + ((yy - 110) / 150.0) ** 2))
    idx = dither(.10 + .9 * foot() + .8 * np.clip((corner - .7) / .6, 0, 1) + 1.1 * glow * fbm(xx / 90, yy / 90, 2.0, 5))

    def tile(x, y, w, h, top, left, right, depth):
        half_w, half_h = w // 2, h // 2
        for col in range(max(0, -x), min(w, W - x)):
            in_ = half_w - abs(col + .5 - half_w)                     # how far in from the nearer side point
            a, b = half_h - in_ * half_h / half_w, half_h + in_ * half_h / half_w
            for row in range(max(0, -y), min(h + depth, H - y)):
                if a <= row + .5 < b: idx[y + row, x + col] = top
                elif b <= row + .5 < b + depth: idx[y + row, x + col] = left if col < half_w else right

    N, ox, oy = 36, 376, 150
    at = lambda i, j: (ox + (i - j) * TW // 2 - TW // 2, oy + (i + j) * TH // 2)
    rough = lambda i, j: float(noise(i / 6.0, j / 6.0, 5.0) - .5) * .8 + float(noise(i / 2.2, j / 2.2, 8.0) - .5) * .35
    loose, held = [], set()
    for i, j in sorted(((i, j) for i in range(N) for j in range(N)), key=lambda t: (t[0] + t[1], t[0])):
        age = ((i - j) / N - .06) * 1.9 + rough(i, j)                 # how long this tile has been free
        if age <= 0:
            held.add((i, j)); continue
        age = min(age, 1.5)
        if r.random() < .08 + .42 * max(0, age - .35):
            if r.random() < .85: loose.append((*at(i, j), age, True))
            continue
        loose.append((*at(i, j), age, False))
    # what still holds: thick at its front edges, lit on the near side
    for i, j in sorted(held, key=lambda t: (t[0] + t[1], t[0])):
        x, y = at(i, j)
        front = (i + 1, j) not in held or (i, j + 1) not in held
        deep = 16 + int(noise(i / 3.0, j / 3.0, 2.0) * 14) if front else 4
        top = 3 if i == 0 or j == 0 or (i * 7 + j * 13) % 29 == 0 else 2
        tile(x, y, TW - 2, TH - 1, top, 3 if front and (i, j + 1) not in held else 1, 1 if front else 0, deep)
        for row in range(7, deep, 5):                                 # courses in the thickness
            for k in range(0, TW - 2, 2):
                at_y = y + TH // 2 + row + min(k, TW - 3 - k) // 2
                if 0 <= x + k < W and 0 <= at_y < H and idx[at_y, x + k] > 0: idx[at_y, x + k] -= 1
    scatter(idx, r, 500, [2, 3, 4], [.6, .3, .1])
    keep(stands=idx.copy(), held=held, loose=loose, dice=r.bit_generator.state)
    for x, y, age, dust in loose:
        lift = age ** 1.7 * (90 + 110 * r.random()); drift = age ** 1.5 * (110 + 190 * r.random()) + r.normal() * age * 12
        nx, ny = int(round(x + drift)), int(round(y - lift + r.normal() * age * 10))
        hot = min(7, 2 + int(age * 5.2 + r.random() * 1.4))
        if dust:
            for _ in range(r.integers(2, 7)):
                px, py = nx + int(r.normal() * 9), ny + int(r.normal() * 8)
                s = 2 if r.random() < .25 else 1; level = min(7, max(2, hot - int(r.integers(0, 3))))
                if 0 <= px < W - 1 and 0 <= py < H - 1: idx[py:py + s, px:px + s] = level
            continue
        shrink = max(.25, 1.12 - age * .62) if r.random() > .07 else max(.5, 1.5 - age * .6)
        w = max(4, int((TW - 2) * shrink) // 2 * 2); h = max(2, int(round(w / 2)))
        if age > .30 and r.random() < .35: h = max(2, h // 3)         # turning edge on
        tile(nx, ny, w, h, hot, max(1, hot - 2), max(0, hot - 3), max(1, int(round(6 * shrink))))
        if .05 < age < .45: tile(x, y + 2, TW - 2, TH - 1, 1, 1, 0, 0)          # where it lay
    return idx

# ---------------------------------------------------------------- 3. the lights go out
def blackout_clouds(x, y): return np.clip(fbm(x / 130, y / 34, 3.0, 5) - .5, 0, 1) * 3.0

def blackout():
    """A city losing its power from the right. Over the dark part the stars come back."""
    r = np.random.default_rng(12)
    skyline, water = 392, 452
    lit_air = np.clip(1.15 - xx / W * 1.45, 0, 1)                     # the city's glow on the air
    sky = .12 + 3.3 * lit_air * np.exp(-np.clip(skyline - yy, 0, None) / 85.0) \
        + .9 * np.clip((np.hypot(xx / W * 2 - 1, yy / H * 2 - 1) - .8) / .5, 0, 1)
    keep(air=sky); sky = sky + blackout_clouds(xx, yy) * lit_air * np.clip((yy - 140) / 200, 0, 1)
    off = (yy - (-0.52 * (xx - 700) + 150)) / 1.13                    # the galaxy overhead, which only the dark can show
    dark = np.clip((xx / W - .34) * 2.2, 0, 1)
    band = np.exp(-(off / 62.0) ** 2) * np.clip(fbm(xx / 46, yy / 46, 6.0, 5) * 2.7 - .75, 0, 1.4)
    rift = np.clip((fbm(xx / 22, yy / 22, 9.0) - .47) * 5, 0, 1) * np.exp(-((off + 6) / 24.0) ** 2)
    haze = 2.5 * band * dark * (1 - .8 * rift); idx = dither(sky + haze); keep(haze=haze)
    above = (yy < skyline - 6) * (dark ** 1.6 + .02)
    scatter(idx, r, 1500, [2, 3, 4, 5], [.45, .3, .17, .08], above)
    scatter(idx, r, 2200, [3, 4, 5], [.6, .28, .12], above * np.exp(-(off / 48.0) ** 2) * (1 - rift))
    scatter(idx, r, 110, [6, 7], [.6, .4], above)
    for a, b, size in [(742, 66, 4), (858, 196, 3), (606, 40, 2), (910, 30, 2), (520, 130, 2)]: spark(idx, a, b, size)

    power = lambda x, more=0: float(np.clip((600 - x) / 250.0 + more, 0, 1))
    lamps = []                                                        # what the water will mirror

    def box(x, y, w, h, level, window=None):                          # window: its building, its colors, its chance of light, lit
        if LOG is not None: LOG.append((x, y, w, h, level, window))
        idx[max(0, y):max(0, y + h), max(0, x):max(0, x + w)] = level

    # three rows of buildings, far to near: base, heights, widths, wall, edge, gap
    for row, (base, low, high, thin, wide, wall, edge, gap) in enumerate((
            (skyline + 14, 16, 66, 10, 26, 2, 3, 0), (skyline + 34, 22, 112, 16, 40, 1, 2, 1), (water, 26, 92, 24, 58, 0, 2, 3))):
        x = -8
        while x < W:
            w = int(r.integers(thin, wide)); mid = x + w / 2
            h = int(low + (high - low) * r.random() ** 2)
            if row < 2: h = int(h * (1 + .65 * np.exp(-((mid - 214) / 120.0) ** 2)))          # down town
            elif 250 < mid < 330: h = int(h * .55)
            top = base - h
            body, rim = (1, 2) if row == 0 and mid > 560 else (wall, edge)
            box(x, top, w, water - top, body)
            box(x, top, w, 1, rim); box(x, top, 1, water - top, rim)
            roof = r.random()
            if roof < .18: box(x + w // 2 - 3, top - 5, 7, 5, body); box(x + w // 2 - 3, top - 5, 7, 1, rim)
            elif roof < .34:
                box(x + w // 2, top - 12, 1, 12, rim)
                if power(mid) > .2: put(idx, x + w // 2, top - 13, 6)
            p = power(mid, (r.random() - .5) * .9); me = (row, x, w, top, base, p)          # it goes dark more or less at once
            if p > .05:
                step_x, step_y = ((3, 4), (4, 5), (5, 6))[row]; ww, wh = ((1, 1), (2, 2), (2, 3))[row]
                tone = [[4, 5, 6], [5, 6, 7], [3, 4, 5]][r.choice(3, p=[.5, .2, .3])]
                full = r.random(200)
                for k, wy in enumerate(range(top + 3, base - 2, step_y)):
                    share = .9 if full[k] < .22 else .34
                    for wx in range(x + 3, x + w - 2 - ww, step_x):
                        if r.random() >= share * p:
                            if 0 <= wx < W - 2: box(wx, wy, ww, wh, body + (row > 0), (me, tone, share * p, False))
                        elif 0 <= wx < W - 2:
                            level = int(r.choice(tone, p=[.55, .33, .12]))
                            if row == 0: level = max(3, level - 1)
                            box(wx, wy, ww, wh, level, (me, tone, share * p, True))
                            if r.random() < .5: lamps.append((wx, wy, level))
            else:
                for wy in range(top + 4, base - 2, 6):
                    for wx in range(x + 3, x + w - 3, 5):
                        if row and r.random() < .3: box(wx, wy, 2, row + 1, body + 1, (me, [4, 5, 6], 0, False))
                if r.random() < .35:                                  # one window still burning
                    wx = x + int(r.integers(2, max(3, w - 3))); wy = top + int(r.integers(3, max(4, h - 4)))
                    if 0 <= wx < W - 2: box(wx, wy, 1, 2, 6, (me, [6], 1, True)); lamps.append((wx, wy, 6))
            x += w + int(r.integers(0, gap + 1))
    box(0, water - 3, W, 3, 0)                                        # the street along the water
    for x in range(6, W, 17):
        if power(x, (r.random() - .5) * .4) > .3:
            put(idx, x, water - 5, 7)
            for dx, dy in ((0, 1), (-1, 0), (1, 0)): put(idx, x + dx, water - 5 + dy, 5)
            lamps += [(x, water - 5, 7), (x, water - 8, 6)]
    # the river: a dim mirror, and every light drawn out below itself
    depth = (yy - water) / (H - water)
    across = np.clip(xx.astype(int) + ((noise(xx / 9, yy / 2.2, 1.0) - .5) * 7).astype(int), 0, W - 1)
    mirror = idx[np.clip(2 * water - yy.astype(int) - 1, 0, H - 1), across]
    ripple = noise(xx / 17, yy / 1.6, 4.0)
    plain = dither(1.0 + .85 * np.clip(depth, 0, 1) + .7 * lit_air * np.exp(-depth * 3))
    river = np.where((ripple > .46) & (mirror > 1), np.clip(mirror - 2, 1, 5), plain)
    river = np.where(ripple < .25, np.maximum(plain - 1, 1), river)
    idx[water:] = river[water:]
    for wx, wy, level in lamps:
        y = water + int((water - wy) * .62) + 1
        for k in range(2 + int(r.random() * 9)):
            at_y = y + k * 2 - int(r.integers(0, 2))
            if water < at_y < H - 4:
                sway = int(round((float(noise(wx / 7.0, at_y / 2.0, 2.0)) - .5) * 6))
                part = slice(max(0, wx + sway - 1), min(W, wx + sway + 2))
                idx[at_y, part] = np.maximum(idx[at_y, part], max(2, level - 1 - k // 2))
                if LOG is not None: LOG.append((wx, wy, level, at_y, max(2, level - 1 - k // 2)))
    return idx

# ---------------------------------------------------------------- 4. the first light
def first_light():
    """The oldest light there is, the whole sky at once in Mollweide's oval: warm and cold patches a hair apart."""
    r = np.random.default_rng(20)
    cx, cy, a, b = 560, 250, 330.0, 165.0
    X, Y = (xx + .5 - cx) / a, (cy - yy - .5) / b
    inside = X * X + Y * Y <= 1
    th = np.arcsin(np.clip(Y[inside], -1, 1))                          # the oval, backwards, to the sphere
    lat = np.arcsin(np.clip((2 * th + np.sin(2 * th)) / np.pi, -1, 1))
    lon = np.pi * X[inside] / np.maximum(np.cos(th), 1e-6)
    p = np.stack([np.cos(lat) * np.sin(lon), np.sin(lat), np.cos(lat) * np.cos(lon)], 1).astype(np.float32)
    # waves of the sizes the early universe rang at: a broad swell and three peaks
    ks, amps = [], []
    for k, n, gain, spread in ((5.0, 90, .55, 2.0), (19.0, 260, 1.0, 3.0), (44.0, 320, .62, 5.0), (68.0, 260, .40, 6.0)):
        d = r.standard_normal((n, 3)); d /= np.linalg.norm(d, axis=1)[:, None]
        ks.append(d * (k + r.standard_normal(n) * spread)[:, None]); amps.append(np.full(n, gain * np.sqrt(2 / n)))
    ks, amps = np.concatenate(ks).astype(np.float32), np.concatenate(amps).astype(np.float32)
    phase = (r.random(len(amps)) * 2 * np.pi).astype(np.float32)
    T = np.concatenate([np.cos(p[i:i + 4000] @ ks.T + phase) @ amps for i in range(0, len(p), 4000)])
    keep(oval=(cx, cy, a, b), waves=(ks, amps, phase, float(T.std())))
    T /= T.std()
    rho = np.hypot(X, Y)
    idx = dither(.55 + .55 * foot(130) + .7 * np.clip((corner - .7) / .6, 0, 1) + 1.3 * np.exp(-np.clip(rho - 1, 0, None) * 7.0) * (rho > 1))
    heat = np.zeros_like(xx); heat[inside] = np.clip(2.85 + .86 * T + .05 * np.clip(T, 0, None) ** 2, 1, 6.4)
    idx[inside] = dither(heat, .7)[inside]
    idx[np.abs(rho - 1) * b < .75] = 3
    out = (((xx - cx) / (a + 14)) ** 2 + ((yy - cy) / (b + 14)) ** 2) > 1
    scatter(idx, r, 500, [2, 3, 4, 6], [.55, .3, .12, .03], out * (yy < H - 24))
    for deg in range(0, 360, 5):                                       # ticks round it: a measured thing
        t = np.radians(deg); long = deg % 45 == 0
        for k in range(8, 18 if long else 12):
            put(idx, int(cx + (a + k) * np.cos(t)), int(cy - (b + k) * np.sin(t)), 4 if long else 3)
    return idx

# ---------------------------------------------------------------- 5. an attractor
def clifford(r, hist):
    """Runs the points and counts them into `hist`, two to a square each way; after each turn hands back where the points
    that are on the picture were before it, and the half squares they are in now."""
    a, b, c, d = 1.7, 1.7, .6, 1.2
    cx, cy, sx, sy, lean = 588, 256, 222, 104, -.12
    x, y = r.random((2, 200000)).astype(np.float32)
    for turn in range(440):
        u, v = x, y
        x, y = np.sin(a * y) + c * np.cos(a * x), np.sin(b * x) + d * np.cos(b * y)
        if turn < 20: continue
        px = ((cx + (x * np.cos(lean) - y * np.sin(lean)) * sx) * 2).astype(np.int32)
        py = ((cy + (x * np.sin(lean) + y * np.cos(lean)) * sy) * 2).astype(np.int32)
        ok = (px >= 0) & (px < W * 2) & (py >= 0) & (py < H * 2)
        hist += np.bincount(py[ok] * W * 2 + px[ok], minlength=W * H * 4)
        yield u[ok], v[ok], px[ok], py[ok]

def attractor():
    """Two hundred thousand points that never repeat and never leave one shape (Clifford's map)."""
    r = np.random.default_rng(1)
    hist = np.zeros(W * H * 4)
    for _ in clifford(r, hist): pass
    hist = hist.reshape(H, 2, W, 2).sum((1, 3))
    full = np.log1p(np.quantile(hist[hist > 0], .9985))
    level = 7.1 * np.clip(np.log1p(hist) / full, 0, 1) ** 1.75
    glow = np.exp(-(((xx - 600) / 300.0) ** 2 + ((yy - 270) / 190.0) ** 2))
    sky = .25 + .55 * glow * (.4 + fbm(xx / 70, yy / 70, 3.0)) + 1.05 * foot(120) + .85 * np.clip((corner - .65) / .6, 0, 1)
    idx = dither(np.maximum(level, sky) + np.minimum(level, sky) * .2); keep(count=hist, full=full, sky=sky)
    scatter(idx, r, 500, [2, 3, 4], [.62, .3, .08])
    return idx

ALL = {"galaxy": galaxy, "event-horizon": horizon, "loose-tiles": loose_tiles, "blackout": blackout,
       "first-light": first_light, "attractor": attractor}

def save(themes, name, idx):
    """A picture of eight colors: a palette PNG is small and quick to open."""
    im = Image.fromarray(np.repeat(np.repeat(idx.astype(np.uint8), SCALE, 0), SCALE, 1), "P")
    for theme, ramp in RAMPS.items():
        shown = SHOWS[theme].split() if theme in SHOWS else list(ALL)
        if name not in shown: continue
        out = themes / theme / "backgrounds"; out.mkdir(parents=True, exist_ok=True)
        im.putpalette(bytes.fromhex(ramp.replace("#", "").replace(" ", "")))
        im.save(out / f"{'' if theme == 'entropy' or theme in SHOWS else '0-'}{shown.index(name)}-{name}.png", optimize=True)

def every():
    """All paintings by name: the six, and those of the other themes."""
    import others; return ALL | others.ALL

if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    all_ = every(); out = pathlib.Path(sys.argv[1]); names = sys.argv[2:] or list(all_)
    if bad := set(names) - set(all_): sys.exit(f"no wallpaper called {', '.join(sorted(bad))}; there are {', '.join(all_)}")
    for n in names: t = time.time(); save(out, n, all_[n]()); print(f"{n}: {time.time() - t:.0f} s", flush=True)
