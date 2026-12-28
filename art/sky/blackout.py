from parts import *

SKY, WINDOW, MAST, LAMP, CANDLE = 8, 1, 2, 3, 4                       # what blackout.frag calls them too
FAILS, WAKES = 1, 2

def parts(out):
    """The city with every light off, the lights it has, and the air. A light also lies in the river, where it is drawn out.

    city:   what a square shows without light (8: the sky) + 16 * what its building does; its own number; its building
    lights: the light's level + 8 if lit at the start + 16 * its kind; its chance of light; its floor, or a star
    sky:    the air in two bytes, the haze of the galaxy.   clouds: a strip that closes.   ripples: the noise of wallpapers.py
    """
    idx, log, kept = take_apart(w.blackout); r = np.random.default_rng(31); water = 452
    city = np.zeros((H, W, 3), np.uint8); lights = np.zeros((H, W, 3), np.uint8); city[:water, :, 0] = SKY
    first = next(i for i, e in enumerate(log) if len(e) == 6); street = max(i for i, e in enumerate(log) if len(e) == 6)
    stars = np.zeros((H, W), np.uint8); beat = beats()
    for x, y, level, _ in log[:first]: stars[y, x] = np.maximum(stars[y, x], level)
    for x, y in zip(*(a[::-1] for a in np.nonzero(stars == 7))):       # the rays of a near star go with it
        arms = [(y, x + k) for k in range(-4, 5)] + [(y + k, x) for k in range(-4, 5)]
        if all(0 <= a < H and 0 <= b < W for a, b in arms) and min(stars[y, x - 1], stars[y, x + 1], stars[y - 1, x], stars[y + 1, x]) == 6:
            beat[y - 4:y + 5, x - 4:x + 5] = beat[y, x] // 4 * 4
    city[..., 1] = beat * (stars > 2); lights[..., 2] = stars * 32

    numbers, windows = {}, []                                         # a building's number; every window and lamp there is
    def building(me):
        row, x, wide, *_, p = me; n = numbers.setdefault(me, len(numbers) + 1); mid = x + wide / 2
        return n, FAILS if p > .15 and 370 < mid < 575 else WAKES if p <= .05 and 520 < mid < 700 and row else 0
    def light(x, y, wide, high, off, *what):
        """A window or a lamp, in the city or drawn out in the river: `what` is does, own, number, level, lit, kind, chance, floor."""
        does, own, number, level, lit, kind, chance, floor = what
        spot = np.s_[max(0, y):max(0, y + high), max(0, x):max(0, x + wide)]
        if off is not None: city[spot + (0,)] = off
        city[spot + (0,)] = city[spot + (0,)] % 16 + 16 * does; city[spot + (1,)] = own; city[spot + (2,)] = number
        lights[spot] = level + 8 * lit + 16 * kind, chance, floor

    for i, e in enumerate(log[first:], first):
        if len(e) == 4 and i < street: light(e[0][0], e[1][0], 1, 1, None, 0, r.integers(256), 0, 6, 1, MAST, 255, 0)
        elif len(e) == 4:                                              # street lamps: the last ones before the dark fail too
            x, y, level, _ = e; x = int(x[0]); post = (x + 1) // 17
            light(x, int(y[0]), 1, 1, None, FAILS if x > 470 else 0, post, 200 + post, int(level[0]), 1, LAMP, 255, 0)
        elif len(e) == 6 and e[5] is None:
            x, y, wide, high, level, _ = e; spot = np.s_[max(0, y):max(0, y + high), max(0, x):max(0, x + wide)]
            city[spot] = level, 0, 0; lights[spot] = 0
        elif len(e) == 6:
            x, y, wide, high, level, (me, tone, chance, lit) = e; row, _, _, top, base, p = me; n, does = building(me)
            hot = level if lit else int(r.choice(tone, p=[.55, .33, .12])) if len(tone) == 3 else tone[0]
            if row == 0 and not lit: hot = max(3, hot - 1)
            if does == WAKES and chance == 0: chance = .8; lit = r.random() < .8
            off = (1 if me[1] + me[2] / 2 > 560 else 2) if row == 0 else [None, 2, 1][row]
            kind = CANDLE if chance == 1 else WINDOW
            if kind == CANDLE: does = 0
            what = (does, r.integers(256), n, hot, int(lit), kind, round(chance * 255), int(np.clip((base - y) / (base - top), 0, 1) * 255))
            light(x, y, wide, high, off, *what); windows.append((x, y, what))

    # in the river: the strokes of the still picture first, then those of the windows that are dark in it
    lit = {(x, y, what[3]): what for x, y, what in windows if what[4] and what[0] != WAKES}; taken = np.zeros((H, W), bool)
    def stroke(x, at_y, level, what):
        if not (taken[at_y, x] and lights[at_y, x, 0] % 8 >= level):
            light(x, at_y, 1, 1, None, *what[:3], level, *what[4:]); taken[at_y, x] = True
    for x, y, level, at_y, drawn in (e for e in log if len(e) == 5):
        post = (x + 1) // 17
        stroke(x, at_y, drawn, lit.get((x, y, level)) or (FAILS if x > 470 else 0, post, 200 + post, 0, 1, LAMP, 255, 0))
    first_ones = taken.copy()
    for x, y, what in windows:
        if (what[4] and what[0] != WAKES) or r.random() < .5 or not 0 <= x < W: continue
        for k in range(2 + int(r.random() * 9)):
            at_y = water + int((water - y) * .62) + 1 + k * 2 - int(r.integers(0, 2))
            if water < at_y < H - 4 and not first_ones[at_y, x]: stroke(x, at_y, max(2, what[3] - 1 - k // 2), what)

    long, blend = 2880, 480                                           # the clouds go round in this many squares
    x, y = np.meshgrid(np.arange(0, long + 4, 2, dtype=np.float32), np.arange(140, 392, dtype=np.float32))
    k = np.clip((x - (long - blend)) / blend, 0, 1); k = k * k * (3 - 2 * k)
    clouds = w.blackout_clouds(x, y) * (1 - k) + w.blackout_clouds(x - long, y) * k
    save(out, "city", *np.moveaxis(city, 2, 0)); save(out, "lights", *np.moveaxis(lights, 2, 0))
    save(out, "sky", *fine(kept["air"][:392] / 8), byte(kept["haze"][:392] / 4)); save(out, "clouds", byte(clouds / 1.25))
    # sixteen layers of the noise, 64 x 64 each, and beside each the next one
    g = np.moveaxis(w._grid, 2, 0).swapaxes(1, 2)[:16]; sheet = lambda g: g.reshape(4, 4, 64, 64).swapaxes(1, 2).reshape(256, 256)
    save(out, "ripples", byte(sheet(g)), byte(sheet(np.roll(g, -1, 0))))
    does = {m: sum(building(b)[1] == m for b in numbers) for m in (0, FAILS, WAKES)}
    return {"buildings": len(numbers), "steady, fail, wake": does, "windows": len(windows), "clouds up to": round(float(clouds.max()), 2), "haze": round(float(kept["haze"].max()), 2)}
