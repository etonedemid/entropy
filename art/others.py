"""The paintings of the other themes, by the same hand as the six in wallpapers.py: galaxies of other shapes, which the shader of
the galaxy turns, and pictures through which light runs in waves, as through the attractor.

A galaxy hands back what a theme sees; what the shader needs of it stays in SPIRALS. A picture of waves says with keep(phase=..)
how far along each square lies, in radians, and with keep(swing=..) how much of the wave it takes.
"""
import numpy as np
from wallpapers import W, H, xx, yy, corner, foot, dither, noise, fbm, keep, put, pick, scatter, spark
import runpy, pathlib
import wallpapers as w

# ---------------------------------------------------------------- galaxies
# Where each lies, how it leans, how flat we see it, how far it reaches; its heart: size, squash, gain; what the dust hides of that
SPIRALS = {
    "pinwheel":  dict(at=(596, 262), lean=24, flat=.90, reach=350, heart=(15, .92, 1.5), veil=.45),
    "barred":    dict(at=(560, 262), lean=-24, flat=.62, reach=360, heart=(17, .80, 1.7), veil=.5),
    "sombrero":  dict(at=(566, 268), lean=-13, flat=.17, reach=410, heart=(50, .80, 2.0), veil=.95),
    "halo":      dict(at=(588, 262), lean=18, flat=.80, reach=335, heart=(24, .88, 2.0), veil=0)}

def ramp(v, a, b): return np.clip((v - a) / (b - a), 0, 1)

def arms_of(u, v, m, pitch, turn, seed, rough=(.62, .2)):
    """Radius, angle, and how far a point is from the nearest of m winding arms, in squares."""
    R = np.hypot(u, v) + 1e-3; th = np.arctan2(v, u)
    warp = (fbm(u / 80, v / 80, seed) - .5) * rough[0] + (fbm(u / 22, v / 22, seed + 3) - .5) * rough[1]
    phi = th - np.log(R / 40) / pitch + turn + warp; part = 2 * np.pi / m
    near = (phi + part / 2) % part - part / 2
    return R, th, phi, near * R * pitch / np.hypot(1, pitch) * 1.3 * m / 2 * 1.0

def pinwheel(u, v):
    """Face on: two arms that split into many, ragged, full of knots."""
    R, th, phi, d = arms_of(u, v, 2, .52, 1.1, 51.0, (.9, .26)); _, _, phi5, d5 = arms_of(u, v, 5, .40, .4, 57.0, (1.5, .5))
    core = 1 - np.exp(-(R / 34) ** 3); rim = np.clip((345 - R) / 110, 0, 1); width = 13 + R * .085
    lnr = np.log(R); c2, s2 = np.cos(phi * 2), np.sin(phi * 2)
    grain = fbm(c2 * 3 + lnr * 2, s2 * 3, lnr * 11, 5); cloud = fbm(u / 9, v / 9, 72.0)
    arm = np.exp(-(d / width) ** 2) * (1 - .45 * ramp(R, 170, 320)); many = np.exp(-(d5 / (width * 1.05)) ** 2) * ramp(R, 70, 180) * np.clip((fbm(u / 60, v / 60, 74.0) - .36) * 4.5, 0, 1)
    knots = np.clip(.2 + 2.0 * (cloud - .27), .1, 1.6)
    arms = (arm + .8 * many) * core * rim * np.exp(-R / 420) * knots
    disk = .55 * np.exp(-R / 95) * (.4 + 1.2 * grain) + .28 * (np.exp(-(d / (width * 2.4)) ** 2) + .5 * many) * core * rim * np.exp(-R / 330) * (.4 + 1.2 * grain)
    lane = np.exp(-((d - width * (.4 + .6 * fbm(u / 30, v / 30, 76.0))) / (width * .34 + 1)) ** 2) * np.clip((fbm(c2 * 9, s2 * 9, lnr * 9) - .36) * 3, 0, 1)
    dust = np.clip(.8 * lane, 0, .9) * ramp(R, 24, 60) * rim
    return R, np.clip(arm + .8 * many, 0, 1) * core * rim, 1.25 * arms + disk, dust, cloud

def barred(u, v):
    """A bar of old stars across the middle, and one arm from each of its ends that goes most of the way round."""
    R = np.hypot(u, v) + 1e-3; th = np.arctan2(v, u); long = 118.0
    warp = (fbm(u / 80, v / 80, 81.0) - .5) * .34 + (fbm(u / 20, v / 20, 84.0) - .5) * .15
    phi = th - np.clip(np.log(np.maximum(R, long) / long), 0, None) / .27 + warp
    near = (phi + np.pi / 2) % np.pi - np.pi / 2
    width = 11 + R * .07; d = near * R * .36
    lnr = np.log(R); c2, s2 = np.cos(phi * 2), np.sin(phi * 2)
    grain = fbm(c2 * 3 + lnr * 2, s2 * 3, lnr * 11, 5); cloud = fbm(u / 9, v / 9, 86.0)
    rim = np.clip((350 - R) / 130, 0, 1)
    arm = np.exp(-(d / width) ** 2) * ramp(R, long * .86, long * 1.08) * np.clip(1.25 - ramp(R, 180, 340), 0, 1)
    bar = np.exp(-(np.abs(v) / (17 + 5 * np.cos(u / long * 2))) ** 2.2) * np.clip((long * 1.02 - np.abs(u)) / 26, 0, 1)
    ring = np.exp(-((R - long * 1.05) / 11) ** 2)
    arms = arm * np.clip(.2 + 2.0 * (cloud - .26), .1, 1.6) * np.exp(-R / 600) * rim
    disk = .30 * np.exp(-R / 170) * (.3 + 1.3 * grain) * rim + .36 * ring * (.2 + 1.3 * cloud) + .26 * np.exp(-(d / (width * 2.4)) ** 2) * ramp(R, long * .8, long * 1.2) * rim * (.4 + 1.2 * grain)
    lane = np.exp(-((v - 9 * np.sign(u)) / 4.2) ** 2) * np.clip((long * .95 - np.abs(u)) / 20, 0, 1) * ramp(np.abs(u), 12, 30)
    lane = lane + ramp(R, long * .9, long * 1.2) * np.exp(-((d - width * (.4 + .5 * fbm(u / 30, v / 30, 88.0))) / (width * .36 + 1)) ** 2) * np.clip((fbm(c2 * 9, s2 * 9, lnr * 9) - .34) * 3, 0, 1)
    return R, np.clip(arm + .25 * ring, 0, 1) * rim, 1.45 * arms + .75 * bar * (.7 + .6 * grain) + disk, np.clip(.8 * lane, 0, .88) * rim, cloud

def sombrero(u, v):
    """Almost edge on: a great ball of old stars, a thin disk through it, and a belt of dust round the rim."""
    R, th, phi, d = arms_of(u, v, 2, .16, 0, 91.0, (.5, .2)); lnr = np.log(R); a, b = np.cos(th), np.sin(th)
    c, s = np.cos(phi * 2), np.sin(phi * 2); grain = fbm(c * 3 + lnr * 2, s * 3, lnr * 16, 5); cloud = fbm(u / 11, v / 11, 93.0)
    r = R - 14 * (fbm(a * 3, b * 3, 95.0) - .5); rim = np.clip((408 - r) / 34, 0, 1); knots = np.clip(.3 + 2.2 * (cloud - .3), .1, 1.5)
    belt = np.exp(-(np.abs(r - 322) / 27) ** 4) * (.7 + .8 * fbm(a * 14, b * 14, R / 13)) + .55 * np.exp(-(np.abs(r - 262) / 7) ** 2) * fbm(a * 9, b * 9, R / 6)
    light = (.30 * np.exp(-R / 210) * (.25 + 1.5 * grain) + .52 * np.exp(-((r - 368) / 17) ** 2) * knots + .30 * np.exp(-((r - 284) / 11) ** 2) * (.4 + knots) + .16 * np.exp(-((r - 236) / 12) ** 2) * grain) * rim
    return R, np.clip(np.exp(-((r - 368) / 15) ** 2) + .6 * np.exp(-((r - 284) / 12) ** 2), 0, 1) * rim, light, np.clip(1.25 * belt, 0, .97), cloud

def halo(u, v):
    """A ring of young stars wound out of many threads, round a ball of old ones, with next to nothing between them."""
    R = np.hypot(u, v) + 1e-3; th = np.arctan2(v, u); swirl = th - np.log(R / 40) / .20 + (fbm(u / 60, v / 60, 101.0) - .5) * .8
    a, b, cs, ss = np.cos(th), np.sin(th), np.cos(swirl), np.sin(swirl); lnr = np.log(R)
    threads = fbm(cs * 4 + lnr * 3, ss * 4, lnr * 15, 5); cloud = fbm(u / 8, v / 8, 103.0)
    r = R + (fbm(a * 1.6, b * 1.6, 105.0) - .5) * 60; ring = np.exp(-(np.where(r < 232, (232 - r) / 24, (r - 232) / 34)) ** 2)
    out = np.exp(-((r - 292 - 26 * (fbm(a * 2, b * 2, 107.0) - .5)) / 9) ** 2) * np.clip((fbm(a * 3, b * 3, 109.0) - .42) * 5, 0, 1)
    veil = np.clip((fbm(cs * 3, ss * 3, lnr * 5, 4) - .5) * 5, 0, 1) * ramp(R, 60, 120) * (1 - ramp(R, 170, 215))
    light = ring * np.clip(1.9 * (threads - .26), .04, 1) * np.clip(.35 + 2.0 * (cloud - .3), .2, 1.5) * 1.7 + .10 * np.exp(-((r - 240) / 60) ** 2) + .45 * out * np.clip(2.4 * (cloud - .3), 0, 1) + .15 * veil + .10 * np.exp(-R / 80)
    dust = np.clip((fbm(cs * 9, ss * 9, lnr * 22) - .55) * 5, 0, .8) * ring
    return R, np.clip(ring * np.clip(2.6 * (threads - .3), .15, 1) + .7 * out, 0, 1), light, dust, cloud

DISKS = {"pinwheel": pinwheel, "barred": barred, "sombrero": sombrero, "halo": halo}

def seen_flat(s, x, y):
    """From the picture to the plane of the disk, and to the axes the heart is squashed along."""
    a = np.radians(s["lean"]); dx, dy = x - s["at"][0], y - s["at"][1]
    ax, ay = dx * np.cos(a) + dy * np.sin(a), -dx * np.sin(a) + dy * np.cos(a)
    return ax, ay, ax, ay / s["flat"]

def spiral(name, seed, sparks, many=14000, bright=380, knots=58, friend=None):
    s = SPIRALS[name]; r = np.random.default_rng(seed); ax, ay, u, v = seen_flat(s, xx, yy)
    R, crest, light, dust, cloud = DISKS[name](u, v); inside = R < s["reach"]
    size, squash, gain = s["heart"]; light, dust = light * inside, dust * inside
    front = dust * (1 if s["flat"] > .3 else np.clip(ay / 2 + .5, 0, 1))          # seen from the edge, the far dust is behind the heart
    heart = gain * np.exp(-(np.hypot(ax, ay / squash) / size) ** 1.25)
    level = 7.6 * (1 - np.exp(-1.25 * (light * (1 - dust) + heart * (1 - s["veil"] * front))))
    mist = fbm(xx / 150 + seed, yy / 90, 20.0 + seed, 5)
    sky = .12 + 1.05 * np.clip((corner - .55) / .7, 0, 1) * np.clip(mist * 2.1 - .35, .45, 1.1) + 1.0 * foot(120) * np.clip(.55 + mist, 0, 1.1) + 1.6 * np.clip(mist - .52, 0, 1)
    if friend: sky = np.maximum(sky, friend(r))
    idx = dither(np.maximum(level, sky) + np.minimum(level, sky) * .25); keep(sky=sky)
    where = (crest ** 1.5 * np.exp(-R / 420) + .10 * np.exp(-R / 110)) * inside * (1 - dust) ** 1.5
    x, y = pick(r, where, many); put(idx, x, y, r.choice([1, 2, 3], many, p=[.66, .26, .08]), True)
    x, y = pick(r, where ** 2, bright); put(idx, x, y, r.choice([5, 6, 7], bright, p=[.45, .38, .17]))
    x, y = pick(r, crest ** 5 * (cloud > .52) * (R > 45) * inside + 1e-9, knots)
    for k, (a, b) in enumerate(zip(x, y)):
        for dx, dy, l in [(0, 0, 7), (1, 0, 6), (-1, 0, 5), (0, 1, 5), (0, -1, 6)] + ([(1, 1, 6), (2, 0, 5), (-1, 1, 4)] if k % 4 == 0 else []): put(idx, a + dx, b + dy, l)
    keep(turning=len(w.LOG or ()))
    scatter(idx, r, 1100, [2, 3, 4, 5], [.56, .28, .12, .04]); scatter(idx, r, 46, [6, 7], [.7, .3])
    for a, b, size in sparks: spark(idx, a, b, size)
    return idx

# ---------------------------------------------------------------- light that runs in waves
FULL = 6.0                                                            # the shader's logarithm of the brightest square

def lit(level, sky, phase, swing=.5):
    """A picture out of its light, 0 to 7.1, and the ground under it; for the shader, how far along the wave each square is."""
    level = np.clip(level, 0, 7.1); keep(light=(level / 7.1) ** (1 / 1.75), sky=sky, phase=phase, swing=np.broadcast_to(swing, level.shape) * (level > .15))
    return dither(np.maximum(level, sky) + np.minimum(level, sky) * .2)

def night(seed, low=.14, base=1.0, corners=1.0):
    """The ground most of them have: dark in the middle, a little mist in the corners and at the foot."""
    mist = fbm(xx / 150 + seed, yy / 90, 20.0 + seed, 5)
    return low + corners * np.clip((corner - .55) / .7, 0, 1) * np.clip(mist * 2.1 - .35, .4, 1.1) + base * foot(120) * np.clip(.55 + mist, 0, 1.1) + 1.4 * np.clip(mist - .54, 0, 1)

def blur(a, s):
    """A soft copy, by way of its frequencies; the picture goes on beyond its edges as in a mirror."""
    m = int(s * 3) + 4; b = np.pad(np.asarray(a, np.float64), m, mode="symmetric"); fy, fx = np.fft.fftfreq(b.shape[0]), np.fft.rfftfreq(b.shape[1])
    return np.fft.irfft2(np.fft.rfft2(b) * np.exp(-2 * (np.pi * s) ** 2 * (fx[None] ** 2 + fy[:, None] ** 2)), b.shape)[m:-m, m:-m].astype(np.float32)

def cloth(kind, a, b, c, d, at, size, lean, seed, power=1.75):
    """Points that never repeat and never leave one shape, as in the attractor, by other numbers."""
    r = np.random.default_rng(seed); x, y = r.random((2, 200000)).astype(np.float32); n = W * H
    step = lambda x, y: (np.sin(a * y) + c * np.cos(a * x), np.sin(b * x) + d * np.cos(b * y))
    for _ in range(20): x, y = step(x, y)
    mx, my = (x.min() + x.max()) / 2, (y.min() + y.max()) / 2; hist, C, S = np.zeros((3, n)); co, si = np.cos(lean), np.sin(lean)
    for _ in range(420):
        u = x; x, y = step(x, y); px, py = (x - mx) * size[0], (y - my) * size[1]
        px, py = (at[0] + px * co - py * si).astype(np.int32), (at[1] + px * si + py * co).astype(np.int32)
        ok = (px >= 0) & (px < W) & (py >= 0) & (py < H); q = py[ok] * W + px[ok]; f = u[ok] * 7.0
        hist += np.bincount(q, minlength=n); C += np.bincount(q, np.cos(f), n); S += np.bincount(q, np.sin(f), n)
    hist, C, S = (v.reshape(H, W) for v in (hist, C, S))
    level = 7.1 * np.clip(np.log1p(hist) / np.log1p(np.quantile(hist[hist > 0], .9985)), 0, 1) ** power
    glow = blur(level, 26); sky = night(seed, .16, 1.0, .85) + .55 * glow / glow.max() * (.4 + fbm(xx / 70, yy / 70, seed))
    idx = lit(level, sky, np.arctan2(S, C), .85 * np.hypot(C, S) / (hist + 12)); scatter(idx, r, 520, [2, 3, 4, 6], [.6, .3, .08, .02])
    return idx

def count(px, py, weight=None):
    """How many of the points fall on each square."""
    ok = (px >= 0) & (px < W) & (py >= 0) & (py < H)
    return np.bincount(py[ok].astype(np.int32) * W + px[ok].astype(np.int32), None if weight is None else weight[ok], W * H).reshape(H, W)

def web():
    """Matter as it lies on the largest scale: it falls out of the empty places into sheets, threads and knots."""
    r = np.random.default_rng(8); gh, gw = 720, 1280                    # a sheet of points, moved by a random field (Zeldovich's way)
    fy, fx = np.fft.fftfreq(gh)[:, None], np.fft.rfftfreq(gw)[None]; k = np.hypot(fx, fy); k[0, 0] = 1
    wave = np.fft.rfft2(r.standard_normal((gh, gw))) * k ** -.2 * np.exp(-(k / .012) ** 2); wave[k < 1 / 500] = 0; wave /= k ** 2
    dx, dy = (np.fft.irfft2(2j * np.pi * q * wave, (gh, gw)) for q in (fx, fy)); push = 28 / np.hypot(dx, dy).std(); dense = 0
    y0, x0 = np.mgrid[:gh, :gw] * 1.0
    for _ in range(14): dense = dense + count((x0 + r.random((gh, gw)) + dx * push) * (W / 1180) - 30, (y0 + r.random((gh, gw)) + dy * push) * (H / 640) - 30)
    dense = dense / dense.mean(); soft = blur(dense, 1.6)
    quiet = np.clip(1.0 - .60 * np.exp(-(((xx - 150) / 210) ** 2 + ((yy - 300) / 230) ** 2)), 0, 1)
    level = 7.6 * np.clip(np.log1p(np.clip(dense - .45, 0, None)) / np.log(30), 0, 1) ** 1.25 * quiet
    phase = 2 * np.pi * (5 * fbm(xx / 210, yy / 210, 14.0, 3) + .3 * np.log1p(soft)); glow = blur(level, 14)
    idx = lit(level, night(8, .10, .9, .7) + .5 * glow, phase, .5); scatter(idx, r, 260, [3, 4, 6], [.6, .3, .1])
    x, y = pick(r, np.clip(soft - 7, 0, None) ** 1.5 * quiet, 30)
    for a, b in zip(x, y):
        for dx_, dy_, l in [(0, 0, 7), (1, 0, 7), (-1, 0, 6), (0, 1, 6), (0, -1, 6), (1, 1, 5), (-1, -1, 5)]: put(idx, a + dx_, b + dy_, l)
    return idx

def remnant():
    """What a star left when it burst: a shell of thin cloth that still flies outward, and the small hard star in the middle."""
    r = np.random.default_rng(41); cx, cy, big = 592, 262, 205.0; hist = np.zeros((H, W)); n = 110
    k = r.standard_normal((n, 3)); k /= np.linalg.norm(k, axis=1)[:, None]; long = 3.0 + 15 * r.random(n) ** 1.3; ks = (k * long[:, None]).astype(np.float32)
    amp = (.118 * long ** -.75 * (.6 + .8 * r.random(n))).astype(np.float32); ph = (r.random(n) * 2 * np.pi).astype(np.float32)
    clump = lambda p: np.clip(fbm(p[:, 0] * 1.4 + 9, p[:, 1] * 1.4, p[:, 2] * 1.4 + 5, 3) * 3.4 - 1.05, .16, 1.6)
    for _ in range(30):
        p = r.standard_normal((160000, 3)).astype(np.float32); p /= np.linalg.norm(p, axis=1)[:, None]
        a = p @ ks.T + ph; q = p * (1 + .5 * (np.cos(a) @ amp))[:, None] + 1.0 * (np.sin(a) * amp) @ k.astype(np.float32)
        hist += count(cx + big * (q[:, 0] * .96 - q[:, 1] * .20), cy + big * .93 * (q[:, 1] * .96 + q[:, 0] * .20), clump(p))
    soft = blur(hist, 1.0); hist = .7 * hist + .3 * soft
    level = 7.3 * np.clip(np.log1p(hist) / np.log1p(np.quantile(hist[hist > .3], .997)), 0, 1) ** 2.1
    q = np.hypot(xx - cx, yy - cy) / big; heart = 2.3 * np.exp(-(q / .34) ** 1.3) * (.35 + 1.25 * fbm(xx / 26, yy / 26, 115.0))
    phase = 2 * np.pi * (-1.9 * q + 1.3 * fbm(xx / 110, yy / 110, 121.0, 3))
    idx = lit(np.maximum(level, heart), night(17) + .55 * blur(level, 24), phase, .55)
    scatter(idx, r, 1300, [2, 3, 4, 5], [.56, .28, .12, .04]); scatter(idx, r, 44, [6, 7], [.7, .3])
    for a, b, size in [(cx, cy, 6), (166, 132, 5), (230, 420, 3), (896, 96, 3), (884, 452, 4), (70, 330, 2), (330, 52, 2)]: spark(idx, a, b, size)
    return idx

def discharge():
    """The way a current takes through what does not want to let it: every branch is the shortest one to where it ends."""
    import heapq
    r = np.random.default_rng(6); gw, gh = W // 2, H // 2; hard = (r.random(gw * gh) ** 3.2 * 9 + .35 + 5 * fbm(*np.meshgrid(np.arange(gw) / 9, np.arange(gh) / 9), 131.0).ravel() ** 2).tolist()
    sx, sy = 330, 66; start = sy * gw + sx; far = [1e18] * (gw * gh); back = [-1] * (gw * gh); far[start] = 0.0; heap = [(0.0, start)]; order = []
    while heap:
        d, q = heapq.heappop(heap)
        if d > far[q]: continue
        order.append(q); x, y = q % gw, q // gw
        for dx, dy, l in ((1, 0, 1), (-1, 0, 1), (0, 1, 1), (0, -1, 1), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)):
            u, v = x + dx, y + dy
            if 0 <= u < gw and 0 <= v < gh:
                e = d + l * hard[v * gw + u]
                if e < far[v * gw + u]: far[v * gw + u] = e; back[v * gw + u] = q; heapq.heappush(heap, (e, v * gw + u))
    # only what lies in a leaf-shaped piece of the plane is reached; what passes through a square is its strength
    ox, oy = np.meshgrid(np.arange(gw), np.arange(gh)); dx, dy = ox - sx, oy - sy; th = np.arctan2(dy, dx); reach = 226 * (.62 + .75 * fbm(np.cos(th) * 2 + 3, np.sin(th) * 2, 133.0, 3))
    load = (np.hypot(dx, dy * 1.12) < reach).astype(float).ravel().tolist(); ends = list(load)
    for q in reversed(order):
        if back[q] >= 0: load[back[q]] += load[q]
    load, far, back = np.array(load), np.array(far), np.array(back); top = load.max(); hist, way = np.zeros((2, H, W))
    # drawn at full size: a line from each square to the one before it, as thick and bright as what goes through it
    q = np.nonzero((back >= 0) & (load > 5))[0]; q = q[np.argsort(load[q])]; strong = np.log(load[q] / 5) / np.log(top / 5)
    for s in np.linspace(0, 1, 5):
        x, y = (q % gw) * (1 - s) + (back[q] % gw) * s, (q // gw) * (1 - s) + (back[q] // gw) * s; px, py = (x * 2 + 1).astype(int), (y * 2 + 1).astype(int)
        for ddx, ddy, need in ((0, 0, 0), (1, 0, .50), (0, 1, .50), (-1, 0, .72), (0, -1, .72), (1, 1, .82), (2, 0, .92), (0, 2, .92)):
            ok = (strong > need) & (px + ddx >= 0) & (px + ddx < W) & (py + ddy >= 0) & (py + ddy < H)
            np.maximum.at(hist, (py[ok] + ddy, px[ok] + ddx), .9 + 6.2 * strong[ok] ** 1.15 - (0 if need < .9 else .6)); way[py[ok] + ddy, px[ok] + ddx] = far[q][ok]
    glow = blur(hist ** 2, 3) * .13 + blur(hist ** 2, 11) * .24 + blur(hist ** 2, 40) * .22
    full = np.maximum(hist, np.clip(glow, 0, 3.4)); near = way + 0.0
    for _ in range(12):                                               # the glow beside a branch goes with it
        near = np.where(hist > 0, way, blur(near, 3) / np.maximum(blur((near > 0) * 1.0, 3), 1e-4))
    idx = lit(full, night(6, .10, .9, .8), -near / far[np.isfinite(far)].max() * 2 * np.pi * 7, .55); scatter(idx, r, 420, [2, 3, 4], [.6, .3, .1])
    return idx

def ridges(x, base, high, rough, seed):
    """The height of a chain of hills at each column."""
    return base - high * (.62 * fbm(x / rough, seed, 0.0, 2) + .38 * (1 - np.abs(fbm(x / (rough * .45), seed + 7, 0.0, 5) - .5) * 2) ** 2.0)

def mirror(level, phase, shore, seed, dim=1.0):
    """The lake below the shore: the picture upside down, broken by ripples that grow toward us."""
    deep = (yy - shore) / (H - shore); under = yy >= shore
    sway = (noise(xx / (9 + 26 * np.clip(deep, 0, 1)), yy / (1.0 + 3.2 * np.clip(deep, 0, 1)), seed) - .5) * (2 + 26 * np.clip(deep, 0, 1))
    qx, qy = np.clip(xx + sway, 0, W - 1).astype(int), np.clip(2 * shore - yy * 1.0 - 1 - (yy - shore) * .9, 0, H - 1).astype(int)
    streak = np.clip((noise(xx / 34, yy / 1.5, seed + 3) - .26) * 3, 0, 1)
    return np.where(under, level[qy, qx] * dim * (.52 + .3 * streak), level), np.where(under, phase[qy, qx] + sway * .12, phase)

def aurora():
    """Curtains of light over a frozen lake. The rays stand on their folds, and the light runs along them."""
    r = np.random.default_rng(21); shore = 424; C, S, light = np.zeros((3, H, W))
    for seed, near, long, wide, start, gain in ((1, 1.0, 3.0, 640, .10, 1.0), (4, 2.3, 2.6, 520, 2.5, .8)):
        s = np.linspace(0, 1, 130000); away = near + long * s               # it winds from over our heads to the far shore
        curl = (fbm(s * 9, seed * 3.7, 0.0, 3) - .5) * 190 + 34 * np.sin(s * 70 + 3 * np.sin(s * 17))
        x = 500 + wide * np.cos(2 * np.pi * 1.32 * s + start) * (1 - .5 * s) + curl / away * 1.3; y = shore + 2 - 330 / away + (105 * (fbm(s * 13, seed * 5.1, 3.0, 2) - .5) + 30 * (fbm(s * 45, seed * 6.1, 3.0, 2) - .5)) / away
        # where the curtain turns back it thins out over a long way, each ray at its own place, so that no edge stands there
        pace = np.abs(np.gradient(x)) * len(s) / 1500; loose = ramp(np.abs(np.sin(2 * np.pi * 1.32 * s + start)) + .5 * (fbm(s * 260, seed * 7.7, 9.0, 2) - .5), .10, .70)
        ray = np.clip(.34 + 1.5 * (fbm(s * 150, seed * 1.3, 0.0, 4) - .32), .12, 1.3) * np.clip(.42 + 2.2 * (fbm(s * 9, seed * 2.1, 5.0, 2) - .38), .14, 1.2) * ramp(s, 0, .10) * (1 - ramp(s, .82, 1)) * (.06 + .94 * loose) * np.minimum(1, (pace / 1.6) ** 2 + .01) * 1.4
        up = 235 / away * (.6 + .8 * fbm(s * 60, seed * 4.4, 0.0, 3)) * (.55 + .45 * loose); f = s * 2 * np.pi * 9; low = 16 + 34 * (1 - loose)
        for h in range(0, int(560 / near)):                            # from the sharp lower edge up into nothing
            fade = np.exp(-(h / up) * 1.7) * np.minimum(1, .05 + (h * away / low) ** 1.3) * ray * gain / away ** .5
            keep_ = fade > .004
            if not keep_.any(): break
            px, py, fade, g = (x - h * (x - 600) * .00085)[keep_], (y - h)[keep_], fade[keep_], f[keep_] - h * .006
            light += count(px, py, fade); C += count(px, py, fade * np.cos(g)); S += count(px, py, fade * np.sin(g))
    light = light / np.quantile(light[light > 0], .965); soft = blur(light, 1.0); level = 6.7 * (1 - np.exp(-1.15 * (.5 * light + .5 * soft))) + .7 * np.clip(blur(light, 30) * 2.0, 0, 1.2)
    phase = np.arctan2(blur(S, .8), blur(C, .8)); sky = .16 + .9 * np.clip((corner - .7) / .6, 0, 1) + 1.0 * np.exp(-np.clip(shore - yy, 0, None) / 60)
    line = np.arange(W, dtype=np.float32); far, near = ridges(line, shore + 14, 116, 170, 3.0), ridges(line, shore + 14, 62, 90, 9.0)
    stars = np.zeros((H, W), np.int8); scatter(stars, r, 1500, [2, 3, 4, 5], [.5, .3, .15, .05]); scatter(stars, r, 60, [6, 7], [.7, .3])
    for a, b, size in [(120, 70, 4), (842, 60, 3), (560, 34, 2), (300, 120, 2)]: spark(stars, a, b, size)
    hill = np.where(yy >= near, .0, np.where(yy >= far, 1.0 + .8 * np.exp(-(yy - far) / 7.0), -1)); snow = np.where((yy >= far) & (yy < near), np.clip(1.1 * blur(level, 12), 0, 1.1) * np.exp(-(yy - far) / 16), 0)
    over = hill < 0; level = np.where(over, level, 0); ground = np.where(over, sky, hill + snow)
    level, phase = mirror(level, phase, shore, 141.0); wet = yy >= shore; dark, _ = mirror(ground, phase, shore, 141.0, 1.25); ground = np.where(wet, np.maximum(dark, .55 + .9 * foot(100)), ground)
    ground = np.where(np.abs(yy - shore) < 1.0, .3, ground); idx = lit(level, ground, phase, .55)
    sy, sx = np.nonzero(stars * (over & ~wet)); put(idx, sx, sy, stars[sy, sx])
    return idx

def eclipse():
    """The moon before the sun: only its crown is left, combed out by the field that holds it."""
    r = np.random.default_rng(27); cx, cy, R = 588.0, 254.0, 96.0
    dx, dy = xx - cx, yy - cy; d = np.hypot(dx, dy); th = np.arctan2(dy, dx); q = np.clip(d / R, 1, None); lean = th + .32
    # two wide streamers along the equator, plumes at the poles; every ray bends a little as it leaves
    bend = lean + .16 * (q - 1) * np.sin(lean * 2) + (fbm(dx / 120, dy / 120, 151.0) - .5) * .35
    c, s = np.cos(bend), np.sin(bend); belt = np.abs(c) ** 3
    comb = fbm(c * 11, s * 11, 153.0 + q * .10, 5); hair = noise(c * 46, s * 46, 155.0 + q * .25)
    tall = .34 + 1.15 * belt * (.5 + fbm(c * 3, s * 3, 157.0)) + .35 * np.clip((fbm(c * 5, s * 5, 159.0) - .5) * 4, 0, 1)
    crown = np.exp(-(q - 1) / tall) * np.clip(.30 + 1.9 * (comb - .30) + .55 * (hair - .5), .05, 1.6)
    level = 5.2 * crown + 3.4 * np.exp(-(q - 1) / .10) + 1.5 * np.exp(-(q - 1) / 1.6) * (.6 + .8 * comb); level = np.where(d > R, 7.1 * (1 - np.exp(-level / 3.6)), 0)
    fire = np.clip((fbm(np.cos(th) * 9, np.sin(th) * 9, 161.0) - .60) * 14, 0, 1) * np.clip(1 - (d - R) / 7, 0, 1) * (d > R); level = np.maximum(level, 6.6 * fire)
    face = .10 + .75 * np.clip(fbm(dx / 34, dy / 34, 163.0) - .42, 0, 1) * 2 * (d < R - 3)
    sky = np.where(d > R, night(27, .12), face); phase = 2 * np.pi * (-.20 * q + 3.2 * fbm(c * 5, s * 5, 165.0, 2))        # each streamer in its turn
    idx = lit(level, sky, phase, .44 / (1 + .5 * (q - 1))); out = d > R * 1.25; scatter(idx, r, 900, [2, 3, 4, 5], [.56, .28, .12, .04], out * 1.0 * (yy < H - 24)); scatter(idx, r, 30, [6, 7], [.7, .3], out * 1.0 * (yy < H - 24))
    a = np.radians(-52); ex, ey = int(cx + (R + 1) * np.cos(a)), int(cy + (R + 1) * np.sin(a))          # the last of the sun, in a valley of the rim
    near = np.hypot(xx - ex, yy - ey); idx = np.where(near < 9, np.maximum(idx, dither(9.5 - near * 1.0)), idx).astype(np.int8); spark(idx, ex, ey, 26)
    for x, y, size in [(150, 110, 4), (884, 420, 4), (236, 428, 3), (330, 60, 2), (76, 300, 2)]: spark(idx, x, y, size)
    return idx

def nebula():
    """Columns of dust in front of glowing gas. A cluster of young stars wears them away, and their heads shine where its light lands."""
    r = np.random.default_rng(33); sx, sy = 716.0, 60.0
    wx, wy = (fbm(xx / 64, yy / 64, 171.0, 4) - .5) * 74, (fbm(xx / 64, yy / 64, 177.0, 4) - .5) * 74; X, Y = xx + wx, yy + wy
    cols = np.full((H, W), 720.0)                                     # where the dust begins from above
    for at, top, wide, lean in ((430, 150, 34, .10), (520, 262, 30, .02), (634, 226, 30, -.10), (330, 330, 40, .22), (770, 366, 46, -.2), (900, 330, 60, -.25), (200, 420, 70, .3)):
        cols = np.minimum(cols, top + 150 * np.clip(np.abs(X - at - (Y - top) * -lean) / wide, 0, 6) ** 2.6)
    cols = np.minimum(cols, 470 + 60 * (fbm(xx / 90, 3.0, 181.0) - .5)); rough = fbm(X / 26, Y / 40, 183.0, 5)
    dust = np.clip((Y - cols) / 46 + (rough - .5) * 2.1, 0, 1); dust = dust * dust * (3 - 2 * dust)
    tau = np.zeros((H, W)); steps = 70                                # what lies between a square and the cluster
    for k in range(1, steps):
        f = k / steps; tau += dust[np.clip(sy + (yy - sy) * f, 0, H - 1).astype(int), np.clip(sx + (xx - sx) * f, 0, W - 1).astype(int)]
    far = np.hypot(xx - sx, yy - sy); sun = np.exp(-tau * far / steps / 9.0) / (1 + (far / 330) ** 2)
    nx, ny = (sx - xx) / np.maximum(far, 1), (sy - yy) / np.maximum(far, 1); soft = blur(dust, 1.3); gy, gx = np.gradient(soft); rim = np.clip(-(gx * nx + gy * ny) * 9, 0, 1)
    gas = fbm(xx / 120 + wx / 160, yy / 120 + wy / 160, 187.0, 5); thread = 1 - np.abs(fbm(xx / 46 + wx / 60, yy / 46 + wy / 60, 189.0, 4) - .5) * 2
    glow = (1.0 + 3.4 * np.exp(-(far / 250) ** 1.4)) * np.clip(gas * 2.2 - .45, .08, 1.5) + 1.5 * np.clip((thread - .84) * 6, 0, 1) * np.clip(gas * 2 - .5, 0, 1)
    side = np.clip((xx - 60) / 330, .16, 1); glow = glow * (.25 + .75 * side)
    level = glow * (1 - dust) ** 1.5 + dust * (6.4 * rim * np.clip(sun * 2.4, 0, 1.1) + 2.0 * sun * rough + .16 + .95 * np.clip((fbm(X / 15, Y / 34, 193.0, 4) - .40) * 2.6, 0, 1)) + .8 * np.clip(rim * 2, 0, 1) * sun
    phase = 2 * np.pi * (-far / 260 + 1.2 * fbm(xx / 100, yy / 100, 191.0, 3)); idx = lit(level, night(33, .12, .9, .8), phase, .34)
    open_ = (1 - dust) ** 3; scatter(idx, r, 1200, [2, 3, 4, 5], [.5, .3, .15, .05], open_); scatter(idx, r, 50, [6, 7], [.7, .3], open_)
    a = r.standard_normal((2, 46)) * np.array([[34], [21]]); put(idx, (sx + a[0]).astype(int), (sy + a[1]).astype(int), r.choice([5, 6, 7], 46, p=[.3, .4, .3]))
    for a, b, size in [(716, 60, 8), (694, 44, 5), (742, 78, 5), (764, 38, 4), (672, 84, 3), (140, 110, 4), (300, 60, 3), (910, 170, 3), (70, 280, 2)]: spark(idx, a, b, size)
    return idx

def circuit():
    """A board with its lights out, seen from low above it: chips, coils and tin cans stand on it like a town at night. Traces leave
    the chips in bundles, turn together and end in rings of tin. Signals run along them."""
    r = np.random.default_rng(37); gw, gh, Q = 236, 210, 10              # the board in cells, and squares of its drawing to a cell
    taken = np.zeros((gh, gw), bool); trace_, way = np.zeros((2, gh * Q, gw * Q), np.float32); parts = []
    turn = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
    disk = [(a, b) for a in range(-1, 2) for b in range(-1, 2)]; ring = [(a, b) for a in range(-4, 5) for b in range(-4, 5) if 2.2 < np.hypot(a, b) < 4.3]
    def dot(x, y, l, d, shape):
        for a, b in shape:
            i, j = int(y) + b, int(x) + a
            if 0 <= i < gh * Q and 0 <= j < gw * Q and l >= trace_[i, j]: trace_[i, j] = l; way[i, j] = d
    def part(x, y, wide, deep, high, kind="chip", room=1):
        parts.append((x, y, wide, deep, high, kind)); taken[max(0, y - room):y + deep + room + 1, max(0, x - room):x + wide + room + 1] = True
    def free(x, y): return 0 <= x < gw and 0 <= y < gh and not taken[y, x]
    def trace(x, y, d, plan, l, start):
        """One trace on the grid: straight on, and by an eighth of a turn where the plan says so. It stops before what is there."""
        path = [(x, y)]
        for steps, swing in plan:
            d = (d + swing) % 8; dx, dy = turn[d]
            for _ in range(steps):
                nx, ny = path[-1][0] + dx, path[-1][1] + dy
                cross = dx and dy and not free(path[-1][0] + dx, path[-1][1]) and not free(path[-1][0], path[-1][1] + dy)
                if not free(nx, ny) or cross: break
                path.append((nx, ny))
            else: continue
            break
        if len(path) < 5: return 0
        far = start
        for a, b in path:
            if 0 <= a < gw and 0 <= b < gh: taken[b, a] = True
        for (a, b), (c, e) in zip(path, path[1:]):
            for k in range(Q): dot((a + .5) * Q + (c - a) * k, (b + .5) * Q + (e - b) * k, l, far, disk); far += np.hypot(c - a, e - b) * 6 / Q
        dot((path[-1][0] + .5) * Q, (path[-1][1] + .5) * Q, l + 1.3, far, ring)
        return len(path)
    part(96, 78, 32, 30, 4.2, "heart", 2)
    for k in range(4): part(150 + 7 * k, 70, 3, 56, 5.5, "slot")
    part(58, 84, 16, 16, 2.4); part(70, 122, 22, 16, 2.4); part(112, 128, 14, 12, 2.2); part(60, 54, 14, 10, 2.2); part(100, 44, 18, 14, 2.4); part(136, 36, 12, 12, 2); part(36, 110, 14, 18, 2.4)
    part(170, 36, 26, 18, 9, "fins"); part(20, 74, 16, 14, 2.4); part(38, 92, 9, 9, 2.0); part(130, 150, 30, 14, 10, "fins"); part(176, 140, 18, 18, 2.4); part(90, 160, 16, 16, 2.4)
    for k in range(7): part(97 + 5 * k, 115, 4, 4, 5.5, "can", 0)
    for k in range(5): part(88, 80 + 6 * k, 5, 5, 3, "coil", 0)
    for k in range(4): part(82, 82 + 6 * k, 4, 4, 5.5, "can", 0)
    for k in range(5): part(132, 82 + 5 * k, 4, 4, 5.5, "can", 0)
    for x, y in ((122, 56), (127, 56), (132, 56), (50, 60), (50, 65), (54, 132), (54, 137), (59, 132)): part(x, y, 4, 4, 5.0, "can", 0)
    for x, y, wide, deep, high, kind in list(parts):
        if kind not in ("chip", "heart", "slot"): continue
        for d, n in ((0, deep), (4, deep), (2, wide), (6, wide)):
            at = 0
            while at < n:
                many = min(int(r.integers(3, 9)), n - at); swing = int(r.choice([-1, 1])); a, b, c, e = r.integers(3, 16), r.integers(4, 26), r.integers(5, 54), r.integers(3, 24); l = float(r.choice([3.0, 3.9, 5.0], p=[.35, .4, .25])); back = r.random() < .75
                for k in range(many):
                    s = at + k; lane = k if (swing > 0) == (d in (0, 6)) else many - 1 - k      # the outer one turns later, so they stay side by side
                    sx, sy = {0: (x + wide + 1, y + s), 4: (x - 1, y + s), 2: (x + s, y + deep + 1), 6: (x + s, y - 1)}[d]
                    if 0 <= sx < gw and 0 <= sy < gh: taken[sy, sx] = False
                    trace(sx, sy, d, [(int(a) + (many - 1 - lane), 0), (int(b), swing), (int(c) + lane, -swing if back else swing), (int(e), int(r.choice([-1, 0, 1])) if k == 0 else 0)], l, float(at * 40))
                at += many + int(r.integers(0, 3))
    for _ in range(3600):                                             # what is left over fills with short ones
        x, y, d = int(r.integers(0, gw)), int(r.integers(0, gh)), int(r.integers(0, 4)) * 2
        if free(x, y) and free(x + turn[d][0], y + turn[d][1]): trace(x, y, d, [(int(r.integers(4, 16)), 0), (int(r.integers(2, 12)), int(r.choice([-1, 1]))), (int(r.integers(3, 14)), int(r.choice([-1, 1])))], 2.5, r.random() * 400)
    for _ in range(900):                                              # and with parts no larger than a grain
        x, y = int(r.integers(2, gw - 4)), int(r.integers(2, gh - 4)); wide, deep = ((2, 1), (1, 2))[int(r.integers(0, 2))]; n = int(r.integers(1, 5))
        for k in range(n):
            px, py = (x, y + 2 * k) if wide == 2 else (x + 2 * k, y)
            if px + 2 < gw and py + 2 < gh and not taken[py:py + deep, px:px + wide].any(): part(px, py, wide, deep, .8, "grain", 0)
    # ---- the camera
    N = 2; X, Y = (np.arange(W * N) + .5) / N, (np.arange(H * N) + .5) / N; X, Y = np.meshgrid(X, Y); X, Y = X.astype(np.float32), Y.astype(np.float32)
    F, high, pitch, yaw = 900.0, 74.0, np.radians(36), np.radians(32); look = np.array([np.sin(yaw) * np.cos(pitch), np.cos(yaw) * np.cos(pitch), -np.sin(pitch)])
    right = np.array([np.cos(yaw), -np.sin(yaw), 0]); up = np.cross(right, look)
    aim = np.array((112.0, 92.0, 0.0)); ray0 = look * F + right * (590 - 480) - up * (262 - 270); eye = aim - ray0 * (high / -ray0[2]) ; eye[2] = high
    D = [(look[k] * F + right[k] * (X - 480) - up[k] * (Y - 270)).astype(np.float32) for k in range(3)]
    def seen(p):
        q = np.asarray(p, float) - eye; z = q @ look; return 480 + F * (q @ right) / z, 270 - F * (q @ up) / z
    T = eye[2] / -D[2]; bx, by = eye[0] + D[0] * T, eye[1] + D[1] * T
    ti, tj = np.clip(by * Q, 0, gh * Q - 1).astype(int), np.clip(bx * Q, 0, gw * Q - 1).astype(int); on = (bx >= 0) & (bx < gw) & (by >= 0) & (by < gh)
    light = np.where(on, trace_[ti, tj], 0); along = way[ti, tj]
    halo = blur(trace_[::Q // 2, ::Q // 2] ** 2, 7); hy, hx = np.clip(by * 2, 0, gh * 2 - 1).astype(int), np.clip(bx * 2, 0, gw * 2 - 1).astype(int)
    glow = np.where(on, halo[hy, hx], 0) * .16; ground = .5 + .55 * fbm(bx / 34, by / 34, 77.0, 3) + np.clip(glow, 0, 1.5)
    depth = T.copy()
    # ---- what stands on it, each in its own corner of the picture
    def box(x0, y0, x1, y1, z0, z1, paint):
        nonlocal light, ground, depth
        cs = [seen((a, b, c)) for a in (x0, x1) for b in (y0, y1) for c in (z0, z1)]; ax, ay = zip(*cs)
        s = np.s_[max(0, int(min(ay) * N) - 2):max(0, int(max(ay) * N) + 3), max(0, int(min(ax) * N) - 2):max(0, int(max(ax) * N) + 3)]
        if not depth[s].size: return
        dx, dy, dz = (d[s] for d in D); lo, hi = np.full(dx.shape, 0, np.float32), np.full(dx.shape, 1e9, np.float32); face = np.zeros(dx.shape, int)
        for k, (d, a, b) in enumerate(((dx, x0, x1), (dy, y0, y1), (dz, z0, z1))):
            with np.errstate(divide="ignore", invalid="ignore"): t0, t1 = (a - eye[k]) / d, (b - eye[k]) / d
            near, far = np.minimum(t0, t1), np.maximum(t0, t1); face = np.where(near > lo, k, face); lo = np.maximum(lo, near); hi = np.minimum(hi, far)
        hit = (lo < hi) & (lo < depth[s]); u, v, z = eye[0] + dx * lo, eye[1] + dy * lo, eye[2] + dz * lo
        shade = paint(u, v, z, face); ground[s] = np.where(hit, shade, ground[s]); light[s] = np.where(hit, 0, light[s]); depth[s] = np.where(hit, lo, depth[s])
    def can(cx, cy, rad, z1):
        nonlocal light, ground, depth
        cs = [seen((cx + a, cy + b, c)) for a in (-rad, rad) for b in (-rad, rad) for c in (0, z1)]; ax, ay = zip(*cs)
        s = np.s_[max(0, int(min(ay) * N) - 2):max(0, int(max(ay) * N) + 3), max(0, int(min(ax) * N) - 2):max(0, int(max(ax) * N) + 3)]
        if not depth[s].size: return
        dx, dy, dz = (d[s].astype(np.float64) for d in D); ex, ey = eye[0] - cx, eye[1] - cy; a, b, c = dx ** 2 + dy ** 2, 2 * (ex * dx + ey * dy), ex ** 2 + ey ** 2 - rad ** 2
        q = b * b - 4 * a * c; t = (-b - np.sqrt(np.maximum(q, 0))) / (2 * a); z = eye[2] + dz * t; side = (q > 0) & (z >= 0) & (z <= z1)
        tt = (z1 - eye[2]) / dz; px, py = eye[0] + dx * tt - cx, eye[1] + dy * tt - cy; rr = np.hypot(px, py) / rad; top = rr <= 1
        nx, ny = (ex + dx * t) / rad, (ey + dy * t) / rad; round_ = np.clip(nx * LIGHT[0] + ny * LIGHT[1], 0, 1); edge = 1.6 * np.exp(-((nx * right[0] + ny * right[1] - .82) / .12) ** 2)
        wall = .5 + 2.9 * round_ ** 1.6 + edge * .8 - .5 * (np.abs(z - z1 * .16) < .22); lid = np.where(rr > .86, 4.6, 1.5 + .9 * (px * LIGHT[0] + py * LIGHT[1]) / rad + 1.2 * ((np.abs(px) < .16) | (np.abs(py) < .16)) * (rr < .72))
        hit = np.where(top, tt, np.where(side, t, 1e9)); shade = np.where(top, lid, wall); ok = hit < depth[s]
        ground[s] = np.where(ok, shade, ground[s]); light[s] = np.where(ok, 0, light[s]); depth[s] = np.where(ok, hit, depth[s])
    LIGHT = np.array([-.8, -.6]); LIGHT = LIGHT / np.hypot(*LIGHT)
    mark = np.array(runpy.run_path(str(pathlib.Path(__file__).with_name("galaxy.py")))["small"](32), float); ms = mark.shape[0]
    def lidded(x0, y0, x1, y1, z1, legs=True, sign=False, top=1.25):
        def paint(u, v, z, face):
            s = np.where(face == 0, v, u); a, b = np.where(face == 0, y0, x0), np.where(face == 0, y1, x1)
            e = np.minimum(np.minimum(u - x0, x1 - u), np.minimum(v - y0, y1 - v)); lid = top + .55 * fbm(u / 7, v / 7, x0 * 1.7, 3) + np.where(e < .28, 2.7, 0) + np.where((np.hypot(u - x0 - 2, v - y0 - 2) < .7) & (x1 - x0 > 7), 2.2, 0)
            if sign:
                i, j = ((v - (y0 + y1) / 2) / (y1 - y0) / .62 + .5) * ms, ((u - (x0 + x1) / 2) / (x1 - x0) / .62 + .5) * ms; inside = (i >= 0) & (i < ms) & (j >= 0) & (j < ms)
                lid = np.maximum(lid, np.where(inside, mark[np.clip(i, 0, ms - 1).astype(int), np.clip(j, 0, ms - 1).astype(int)] * 1.0, 0))
            wall = np.where(face == 0, .35, 1.9) + 1.1 * np.clip(z / z1, 0, 1); leg = legs & (z < z1 * .62) & ((s % 1) < .52) & (s > a + .2) & (s < b - .2)
            return np.where(face == 2, lid, np.where(leg, np.where(face == 0, 3.6, 5.6), wall))
        return paint
    order = sorted(parts, key=lambda p: p[0])
    for x, y, wide, deep, tall, kind in order:
        x1, y1 = x + wide, y + deep
        if kind == "heart":
            box(x, y, x1, y1, 0, 1.6, lidded(x, y, x1, y1, 1.6, True, False, .9)); box(x + 3, y + 3, x1 - 3, y1 - 3, 1.6, tall, lidded(x + 3, y + 3, x1 - 3, y1 - 3, tall, False, True, 1.7))
        elif kind == "chip": box(x, y, x1, y1, 0, tall, lidded(x, y, x1, y1, tall))
        elif kind == "grain": box(x + .15, y + .15, x1 - .15, y1 - .15, 0, tall, lambda u, v, z, face, x=x, y=y, wide=wide: np.where(np.abs(((u - x) if wide == 2 else (v - y)) - 1) > .55, np.where(face == 2, 4.2, 2.6), np.where(face == 2, 1.2, .7)))
        elif kind == "slot": box(x, y, x1, y1, 0, tall, lambda u, v, z, face, x=x, y=y, x1=x1, y1=y1, t=tall, long_=wide > deep: np.where(face == 2, np.where(np.abs((v - (y + y1) / 2) if long_ else (u - (x + x1) / 2)) < .5, np.where(((u if long_ else v) % 1) < .5, 4.4, .4), 1.6), np.where(face == 0, .4, 1.6) + 1.2 * (z > t - .5)))
        elif kind == "fins":
            for k in range(0, wide if wide > deep else deep, 2):
                a = (x + k, y, x + k + .9, y1) if wide > deep else (x, y + k, x1, y + k + .9)
                box(*a, 0, tall, lambda u, v, z, face: np.where(face == 2, 4.6, np.where(face == 0, .3, 1.2) + 1.6 * np.clip(z / tall, 0, 1)))
        elif kind == "coil": box(x, y, x1, y1, 0, tall, lidded(x, y, x1, y1, tall, False, False, 2.0))
        elif kind == "can": can(x + wide / 2, y + deep / 2, wide / 2, tall)
    small = lambda a: a.reshape(H, N, W, N).mean((1, 3)); level = np.sqrt(small(light ** 2)); g = small(ground); phase = -along[N // 2::N, N // 2::N] / 210 * 2 * np.pi
    mist = np.clip((small(T) - T.min()) / (2.2 * T.min()), 0, 1) ; fade = np.clip(1.18 - 1.25 * mist, .0, 1) * np.clip(1.25 - .75 * np.hypot((xx - 590) / 620, (yy - 300) / 420) ** 2, .12, 1)
    soft = blur(level ** 2, 5) * .10; g = (g + np.clip(soft, 0, 1.1)) * fade + (1 - fade) * night(37, .14, .8, .7)
    return lit(level * fade ** .7, g, phase, .8)

def sea():
    """The moon over open water at night: every wave that leans the right way shows a piece of it."""
    r = np.random.default_rng(41); mx, my, R, line = 622.0, 168.0, 78.0, 330
    dx, dy = (xx + .5 - mx) / R, (yy + .5 - my) / R; q = np.hypot(dx, dy); z = np.sqrt(np.clip(1 - q * q, 0, 1))
    X, Y, Z = dx * 2.2, dy * 2.2, z * 2.2; plain = fbm(X + 4, Y + 1, Z + 211, 4); pits = 0                       # its dark plains and its craters
    for _ in range(150):
        a = r.standard_normal(3); a /= np.linalg.norm(a); a[2] = abs(a[2]); s = .030 + .17 * r.random() ** 4
        d = np.sqrt((dx - a[0]) ** 2 + (dy - a[1]) ** 2 + (z - a[2]) ** 2) / s; pits = pits + np.where(d < 1.6, .55 * np.exp(-((d - 1) / .22) ** 2) - .42 * (d < .9), 0)
    sun = np.clip(dx * -.42 + dy * -.36 + z * .84, 0, 1) ** .55; moon = (5.9 - 2.7 * np.clip((plain - .47) * 6, 0, 1) + pits) * sun
    cloud = np.clip(fbm(xx / 210, yy / 26, 213.0, 5) * 2.5 - 1.02, 0, 1.2) * np.clip((yy - 30) / 120, 0, 1) * np.clip((line - yy) / 26 + .3, 0, 1); near = np.exp(-np.hypot(xx - mx, (yy - my) * 1.2) / 175)
    air = .16 + 2.5 * np.exp(-np.clip(q - 1, 0, None) / .42) * .55 + 1.15 * near + .95 * np.exp(-np.clip(line - yy, 0, None) / 34) + cloud * (.55 + 3.0 * near)
    disk = q < 1; veil_ = np.clip(cloud * 1.1, 0, .75) * ramp(dy, -.2, .9); sky = np.where(disk, moon * (1 - veil_) + veil_ * 3.2, air)
    # the water: rows of waves that stand closer together the farther out they are
    deep = np.clip(yy - line + .7, .7, None); far = 60 / deep; u, v = (xx - mx) * far, far * 90
    swell = fbm(u / 30 + 9, v / 5.2, 217.0, 4); chop = noise(u / 7.0, v / 1.5, 219.0) * .6 + noise(u / 3.1, v / .8, 221.0) * .4
    # near by, a wave is as large as a hand: thin bright lines on its back, not patches
    line_ = 1 - np.abs(noise(xx / 26 + swell * 5, yy / 3.6 + swell * 7, 227.0) - .5) * 2; near_ = ramp(deep, 34, 120)
    lean = (swell - .5) * 1.4 + (chop - .5) * 1.3; wide = 16 + deep * .60; path = np.exp(-(np.abs(xx - mx) / wide) ** 1.5)
    glint = np.clip((lean + .60 * path - .30) * 7, 0, 1) * (1 - near_) + near_ * np.clip((line_ - .93 + .10 * path + .16 * (swell - .5)) * 14, 0, 1) * np.clip((lean + .8 * path - .22) * 3, 0, 1)
    level = 6.9 * glint * path ** .6 * (.55 + .45 * np.exp(-deep / 110)) + 1.0 * path
    dark = .30 + 1.05 * np.exp(-deep / 26) + .85 * np.clip(.5 + lean * 1.7, 0, 1) * (.5 + .7 * ramp(deep, 10, 160)) + .25 * foot(90)
    wet = yy >= line; ground = np.where(wet, dark, sky); level = np.where(wet, level, 0); ground[line] = 2.2 * np.exp(-np.abs(xx[line] - mx) / 260) + .6
    phase = 2 * np.pi * (2.4 * fbm(u / 14, v / 2.4, 223.0, 2) + 1.8 * noise(u / 7, v / 2.0, 225.0)); idx = lit(level, ground, phase, .9 * np.clip(glint * 2.5, .1, 1))
    clear = (yy < line - 8) * (q > 1.5) * np.clip(1 - cloud * 2, 0, 1); scatter(idx, r, 900, [2, 3, 4, 5], [.5, .3, .15, .05], clear); scatter(idx, r, 26, [6, 7], [.7, .3], clear)
    for a, b, size in [(180, 90, 5), (330, 48, 3), (884, 76, 4), (90, 200, 2), (770, 40, 2)]: spark(idx, a, b, size)
    return idx

# ---------------------------------------------------------------- a world with rings
GIANT = dict(at=(604.0, 256.0), R=158.0, tilt=21.0, lean=-17.0, rings=(1.28, 2.36), sun=(-.72, -.26, .52))
LANES = 170                                                           # so many ringlets, each at its own pace

def giant_cloud(lon, lat):
    """The clouds of the world, 0 to 1: belts, and in them whirls that the wind draws out."""
    w_ = .12 + .88 * np.cos(lat); a, b = np.cos(lon) * w_, np.sin(lon) * w_; s = np.sin(lat); z = s * 4.6
    belt = .52 + .30 * np.sin(s * 15 + 1.3 * np.sin(s * 5)) + .16 * np.sin(s * 37 + 1)
    curl = (fbm(a * 3 + 9, b * 3 + 5, z * 2.6, 4) - .5); fine_ = fbm(a * 7 + 3 * curl, b * 7 + 7, (z + curl * .55) * 5.5, 4) - .5
    spot = np.exp(-(((lon - 3.9 + np.pi) % (2 * np.pi) - np.pi) / .34) ** 2 - ((lat + .36) / .115) ** 2)
    return np.clip(belt + 1.15 * fine_ + .55 * curl + .5 * spot, 0, 1.25)

def giant_ring(q):
    """How bright and how thick the rings are at a distance from the middle, in radii of the world."""
    a, b = GIANT["rings"]; x = (q - a) / (b - a); grain = fbm(q * 26, 3.3, 231.0, 5)
    thick = np.clip(ramp(x, 0, .06) * (.24 + 1.5 * np.clip(grain - .26, 0, 1)), 0, 1) * np.where(x < .24, .55, 1) * (1 - ramp(x, .965, 1.0))
    thick = thick * (1 - .97 * np.exp(-((x - .665) / .032) ** 4)) * (1 - .85 * np.exp(-((x - .90) / .008) ** 2)) * (1 - .5 * np.exp(-((x - .25) / .012) ** 2)) * ((x > 0) & (x < 1))
    return thick * (.62 + .55 * fbm(q * 60, 9.1, 233.0, 3)), thick

def giant():
    """A world of belts and storms with its rings, lit from the left, each in the other's shadow."""
    g = GIANT; r = np.random.default_rng(47); (cx, cy), R = g["at"], g["R"]; tilt, lean = np.radians(g["tilt"]), np.radians(g["lean"]); sun = np.array(g["sun"]) / np.linalg.norm(g["sun"])
    dx, dy = xx + .5 - cx, yy + .5 - cy; ax, ay = (dx * np.cos(lean) + dy * np.sin(lean)) / R, (-dx * np.sin(lean) + dy * np.cos(lean)) / R
    sl = np.array([sun[0] * np.cos(lean) + sun[1] * np.sin(lean), -sun[0] * np.sin(lean) + sun[1] * np.cos(lean), sun[2]])
    # the ball: its axis leans toward us by the tilt, and it is a little flat
    q = np.hypot(ax, ay / .955); ball = q < 1; z = np.sqrt(np.clip(1 - q * q, 0, 1)); up, out = -ay / .955 * np.cos(tilt) + z * np.sin(tilt), ay / .955 * np.sin(tilt) + z * np.cos(tilt)
    lat, lon = np.arcsin(np.clip(up, -1, 1)), np.arctan2(ax, out) + np.pi
    day = ax * sl[0] + ay / .955 * sl[1] + z * sl[2]; light = np.clip(day + .12, 0, 1) ** .72 * (.72 + .28 * z)
    # the rings: where the eye meets their plane, and whether that is in front of the ball
    ry = ay / np.sin(tilt); rq, ra = np.hypot(ax, ry), np.arctan2(ry, ax); bright, thick = giant_ring(rq); front = (ay > 0) | ~ball
    n = np.array([0, -np.cos(tilt), np.sin(tilt)]); px, py, pz = ax, ay, -ry * np.cos(tilt) * -1.0
    P = np.stack([px, py, pz], -1); along = P @ sl; miss = np.sqrt(np.clip((P ** 2).sum(-1) - along ** 2, 0, None)); shade = 1 - ramp(miss, 1.02, .97) * (along < 0)
    # the rings' own shadow on the ball: go from there toward the sun until their plane
    B = np.stack([ax, ay, z], -1); t = -(B @ n) / (sl @ n); hit = B + t[..., None] * sl; cast = np.where((t > 0) & ball, giant_ring(np.sqrt((hit ** 2).sum(-1)))[1], 0)
    light = light * (1 - .72 * cast); seen = front * np.where((rq > g["rings"][0]) & (rq < g["rings"][1]), 1, 0)
    sky = night(47, .12, .9, .8) + .6 * np.exp(-np.clip(q - 1, 0, None) * 3.2) * np.clip(.6 - .5 * (ax * -sl[0] + ay * -sl[1]) / np.maximum(q, .1), 0, 1)
    for mx, my, s in ((330, 152, 5.2), (206, 368, 3.2)):              # two moons
        d = np.hypot(xx - mx, yy - my) / s; m = np.clip(((xx - mx) * sun[0] + (yy - my) * sun[1]) / s + .75 * np.sqrt(np.clip(1 - d * d, 0, 1)), 0, 1); sky = np.where(d < 1, 1.0 + 5.4 * m, sky); q = np.where(d < 1.3, 0, q)
    keep(ball=ball, lat=lat, lon=lon, light=light * ball, rq=rq, ra=ra, rlight=shade * seen, sky=sky)
    level = giant_level(giant_cloud(lon, lat), light * ball, ball, giant_grain(ra, rq) * bright * seen * shade, thick * (seen * shade > 0), sky); idx = dither(level)
    empty = (q > 1) & (thick * seen < .25); scatter(idx, r, 1300, [2, 3, 4, 5], [.56, .28, .12, .04], empty * (yy < H - 24)); scatter(idx, r, 40, [6, 7], [.7, .3], empty * (yy < H - 24))
    for a, b, size in [(140, 104, 5), (884, 92, 3), (262, 436, 4), (76, 300, 2), (870, 446, 3), (340, 50, 2)]: spark(idx, a, b, size)
    return idx

def giant_grain(a, q): return .72 + .56 * fbm(np.cos(a) * q * 9 + 40, np.sin(a) * q * 9 + 40, 237.0, 4)

def giant_level(cloud, light, ball, ring, thick, sky):
    body = (1.05 + 5.3 * cloud) * light + .25
    return np.where(ball, body, sky) * (1 - .92 * thick) + 5.6 * ring

ALL = {
    "pinwheel": lambda: spiral("pinwheel", 11, [(150, 96, 5), (236, 402, 3), (884, 86, 4), (912, 420, 3), (60, 300, 2), (330, 40, 2)], 17000, 420, 80),
    "barred": lambda: spiral("barred", 23, [(128, 150, 4), (820, 84, 5), (300, 60, 2), (884, 330, 3), (190, 440, 3), (700, 470, 2)]),
    "sombrero": lambda: spiral("sombrero", 31, [(196, 96, 5), (772, 402, 4), (884, 120, 3), (90, 420, 3), (420, 60, 2), (640, 470, 2)], 9000, 160, 26),
    "halo": lambda: spiral("halo", 43, [(140, 120, 4), (880, 150, 3), (842, 440, 5), (230, 440, 3), (60, 250, 2)], 15000, 460, 110),
    "veil": lambda: cloth("clifford", -1.4, 1.6, 1.0, .7, (590, 262), (168, 122), -.10, 3),
    "orbits": lambda: cloth("clifford", -1.7, 1.8, -1.9, -.4, (548, 254), (128, 152), -.16, 5),
    "web": web, "remnant": remnant,
    "discharge": discharge,
    "aurora": aurora, "eclipse": eclipse,
    "nebula": nebula, "circuit": circuit, "sea": sea,
    "giant": giant}
