from parts import *

HX, HY, NEAR, FAR = 372, 262, 2.6, 13.5                              # the hole, in squares; the edges of the disk, in radii of the hole
SW, SH = 3000, 1500                                                   # the star map of the picture
SPAN = 1200.0                                                         # what a whole step of the `lens` list is in squares

def gas(wound, rr, rough):
    """The gas after its first life: like that of the picture, but drawn out along its way, because fine grain that passes a
    square many times a second flickers. Two parts: clouds, and the rings they leave on average, which hold still. Near the
    hole the lens shows a small piece of the disk along the whole arc; a dense cloud there would switch all of it on and off
    like a lamp, so clouds are long and faint there."""
    out = 0; far = np.clip((rr - NEAR) / 3.4, 0, 1); wide = .42 + .58 * far
    for o, (round_, amp) in enumerate(((2.2, .5), (3.6, .28), (5.2, .15), (7.0, .08), (8.0, .045))):
        out = out + amp * w.noise(np.cos(wound) * round_ * wide + o * 17.3, np.sin(wound) * round_ * wide + 40, rr * 1.35 * 2 ** o + o * 9.7)
    rings = out.mean(1, keepdims=True); clouds = out - rings; rings = rings - rings.mean(); k = rough / np.hypot(clouds.std(), rings.std())
    return clouds * k * (.45 + .55 * far), np.broadcast_to(rings * k, out.shape)

def rays(hit, rr, az, box):
    """Where every ray of a crossing meets the disk, in three bytes: 12 bits of angle, 12 of radius; radius 0 is a miss."""
    a = np.zeros(hit.shape, np.uint32); d = a.copy()
    a[hit] = np.round(az / (2 * np.pi) % 1 * 4096).astype(np.uint32) % 4096; d[hit] = 1 + np.round((rr - NEAR) / (FAR - NEAR) * 4094).astype(np.uint32)
    x0, y0, x1, y1 = (2 * b for b in box); assert not hit[:y0].any() and not hit[y1:].any() and not hit[:, :x0].any() and not hit[:, x1:].any()
    a, d = a[y0:y1, x0:x1], d[y0:y1, x0:x1]
    return a >> 4, (a & 15) << 4 | d >> 8, d & 255

def star_list(k, swung, rho):
    """Every star of the sky, faint ones first. The shader shows each one twice, on both sides of the hole, as large as the
    lens makes it. Its dice are thrown so that it starts with the very squares it has in the picture."""
    r = np.random.default_rng(12); sy, sx = np.nonzero(k["stars"]); level = k["stars"][sy, sx]
    o = np.argsort(level, kind="stable"); sx, sy, level = sx[o], sy[o], level[o]; n = len(sx)
    lon = (sx + .5) / SW * 2 * np.pi - np.pi; lat = (sy + .5) / (SH - 1) * np.pi - np.pi / 2; size = np.pi / (SH - 1)
    dx, dy, dz = np.cos(lat) * np.sin(lon), np.sin(lat), -np.cos(lat) * np.cos(lon)
    side = np.hypot(dx, dy); psi = np.arctan2(side, dz); ex, ey = dx / side, dy / side
    number = np.full(SW * SH, -1); number[sy * SW + sx] = np.arange(n)
    qx, qy, lit = k["seen"]; y, x = np.nonzero(lit); who = number[qy[y, x] * SW + qx[y, x]]
    behind = np.interp(np.hypot(x + .25 - HX, HY - y - .25), rho, swung) > np.pi
    beat = []
    for image in range(2):
        s = 2 * np.pi - psi if image else psi
        at = np.interp(s, swung[::-1], rho[::-1]); thick = np.abs(np.interp(s + .004, swung[::-1], rho[::-1]) - at) / .004 * size; long = at / side * size
        chance = np.minimum(thick, 1) * np.minimum(long, 1); m = behind == bool(image); d = r.random(n)
        there = np.bincount(who[m], minlength=n) > 0
        shown = (np.abs(HX + at * ex * (1 - 2 * image) - W / 2) < W / 2) & (np.abs(HY - at * ey * (1 - 2 * image) - H / 2) < H / 2)
        beat.append(np.where(there, d * chance, np.where(shown & (chance < 1), chance + d * (1 - chance), d)) * .995)
        if image: continue
        lo, hi = np.full((2, n), 9999), np.full((2, n), -1)
        for c, v in enumerate((x[m], y[m])): np.minimum.at(lo[c], who[m], v); np.maximum.at(hi[c], who[m], v)
        dice = []
        for c, across in enumerate((np.hypot(long * ey, thick * ex), np.hypot(long * ex, thick * ey))):
            a, b = (np.clip(hi[c] - lo[c] + i - across, 0, 1) for i in (1, 2))
            ok = there & (b > a); dice.append(np.where(ok, a + (b - a) * (.1 + .8 * d), r.random(n)))
    nibble = lambda a: np.clip(np.floor(a * 16), 0, 15).astype(np.uint8)
    return (*fine(lon / (2 * np.pi) % 1), level.astype(np.uint8) * 16), (*fine(lat / np.pi + .5), nibble(dice[0]) << 4 | nibble(dice[1])), (byte(beat[0]), byte(beat[1]), np.zeros(n, np.uint8))

def parts(out):
    """Where every ray meets the disk and where it leaves for the sky, the gas by angle and radius, the sky, its stars."""
    idx, log, k = take_apart(w.horizon)
    # the disk: `front` is the first time a ray meets it, `round` the second beside the third
    save(out, "front", *rays(*k["pass0"], (0, 96, 848, 404)))
    save(out, "round", *(np.hstack(a) for a in zip(rays(*k["pass1"], (268, 184, 492, 400)), rays(*k["pass2"], (268, 184, 492, 400)))))
    met = sum((k[f"pass{i}"][0].reshape(H, 2, W, 2).any((1, 3)).astype(np.uint8) << i) for i in range(3))
    # the gas less .607, what it is on average: red as in the picture, green and blue for all the time after, clouds and
    # rings. One column more on each side, so that it closes.
    N = 1024; wound, rr = np.meshgrid(np.arange(-.5, N + 1) / N * 2 * np.pi, NEAR + (np.arange(N) + .5) / N * (FAR - NEAR))
    first = w.horizon_gas(wound, rr); clouds, rings = gas(wound, rr, first.std())
    # near the hole the rings are those the picture shows over the top, so that the bright one stays
    top = np.radians(np.linspace(77, 104, 40))[None]; over = w.horizon_gas(top + 9 / np.sqrt(rr[:, :1]), rr[:, :1]).mean(1, keepdims=True) - .607
    out_ = np.clip((rr - 3.4) / 2.4, 0, 1); rings = rings * out_ + .58 * over * (1 - out_)
    save(out, "gas", *(byte(a / 2.5 + .5) for a in (first - .607, clouds, rings)))
    # the lens: how far a ray swings before it is out, by where it is on the screen, and the other way round
    free = np.isfinite(k["end"]); rho, swung = np.tan(k["away"][free]) * 760, k["end"][free]
    q = np.hypot(xx.astype(np.float64) + .5 - HX, HY - yy - .5)
    save(out, "ray", *fine(np.where(q > rho[0], np.interp(q, rho, swung), 0) / 10.5), met)
    far = np.linspace(swung[-1], 2 * np.pi + .05, 2048); save(out, "lens", *(a[None] for a in fine(np.interp(far, swung[::-1], rho[::-1]) / SPAN)))
    ground = 1.0 * w.foot() + .9 * np.clip((w.corner - .6) / .6, 0, 1)
    save(out, "ground", *fine(ground / 2), byte(np.exp(-((q - k["shadow"] - 1.0) / 1.1) ** 2)))
    s = k["sky"].reshape(SH // 2, 2, SW // 2, 2).mean((1, 3)); save(out, "band", byte(np.hstack([s[:, -1:], s, s[:, :1]]) / 4))
    n = points(out, "stars", star_list(k, swung, rho))
    return {"stars": n, "lens from": round(float(swung[-1]), 5), "gas": [round(float(v), 3) for v in (first.mean(), first.std(), clouds.std(), rings.std())], "sky": round(float(s.max()), 2), "toward": round(float(k["toward"]), 4)}
