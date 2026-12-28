from parts import *

AGE, LOOP = 120.0, 7200.0                            # seconds to one unit of age; everything repeats after two hours
BEDS, RATE, FIRST = .45, 4.4, 20.0                   # new tiles lie below this age; so many lift off in a second, the known ones from here on

def way(a, up, out, nx, ny):
    """How far a tile has come at an age: the wallpaper's formulas, and the way from the edge to where it lay there."""
    return (189.5 * a * a / (a + .13) + a ** 1.5 * (110 + 190 * out) + 12 * a * nx,
            10 * a * ny - a ** 1.7 * (90 + 110 * up) - 2 * (1 - np.exp(-a / .02)))

def reach(row):
    """The age at which the last tiles of a row lie in the wallpaper: the slab is a diamond, so the outer rows end early."""
    return (min(row, 70 - row) / 36 - .06) * 1.9

def whole(a, row):
    """How many of the tiles of a row are still whole at this age: the stream keeps the wallpaper's outline by it."""
    return (.92 - .42 * np.clip(a - .35, 0, None)) / (1 + np.exp((a - reach(row)) / .06))

def parts(out):
    """The slab as it stands, and a list of tiles: where each is born, how it flies, when it crumbles and into what.

    A tile goes round for ever: it appears in a hollow at the edge, rests, flies and falls to dust. How far round it is at the
    start, and where it must have been born to be there, come from the wallpaper, so the first moment is the still picture."""
    idx, log, kept = take_apart(w.loose_tiles)
    ox, oy, N = 376, 150, 36
    stands, held, loose = kept["stands"], kept["held"], kept["loose"]
    dice = np.random.default_rng(); dice.bit_generator.state = kept["dice"]            # the wallpaper's own throws once more
    r = np.random.default_rng(14)

    # what stands: the slab, the night, and a hollow for every tile that has gone
    for x, y, age, dust in loose:
        if age >= BEDS: continue
        for col in range(18):
            in_ = 9 - abs(col + .5 - 9); a, b = 4 - in_ * 4 / 9, 4 + in_ * 4 / 9
            for row in range(9):
                if a <= row + .5 < b and 0 <= x + col < W and y + 2 + row < H: stands[y + 2 + row, x + col] = 1
    lamps = [(i, j) for i, j in sorted(held) if i and j and (i * 7 + j * 13) % 29 == 0 and {(i + 1, j), (i, j + 1)} <= held]
    r.shuffle(lamps); lamp = np.zeros((H, W), np.uint8); slab = np.zeros((H, W), bool)
    for n, (i, j) in enumerate(lamps):
        at = np.s_[oy + (i + j) * 5:oy + (i + j) * 5 + 8, ox + (i - j) * 10 - 10:ox + (i - j) * 10 + 8]
        lamp[at][stands[at] == 3] = n + 1
    for i, j in held: slab[oy + (i + j) * 5:oy + (i + j) * 5 + 30, max(0, ox + (i - j) * 10 - 10):ox + (i - j) * 10 + 10] = True
    beat = np.ones((H, W), np.uint8); own = beats()                                    # 1 holds still; only the sky's stars flicker
    for x, y, level, add in log: beat[y, x] = np.where(slab[y, x], 1, own[y, x])
    save(out, "fixed", stands.astype(np.uint8) * 32, beat, lamp)

    beds = {}
    for i in range(N):
        for j in range(N):
            if (i, j) in held: continue
            rough = float(w.noise(i / 6.0, j / 6.0, 5.0) - .5) * .8 + float(w.noise(i / 2.2, j / 2.2, 8.0) - .5) * .35
            beds.setdefault(i + j, []).append((((i - j) / N - .06) * 1.9 + rough, i - j))
    def bed(row):
        """Where a new tile of this row lies: more often close to the slab."""
        near = [b for b in beds[row] if b[0] < BEDS] or [min(beds[row])]
        p = np.exp([-b[0] / .14 for b in near]); return near[r.choice(len(near), p=p / p.sum())][1]
    b255 = lambda v: int(np.clip(round(v * 255), 0, 255)); bell = lambda v: b255(v / 8 + .5); unbell = lambda b: (b / 255 - .5) * 8

    def crumbs(bits):
        """Up to six squares a tile falls into: how far off, how large, how much darker than the tile, when each goes out."""
        got = [(*(int(np.clip(round(v / .6) + 128, 0, 255)) for v in (dx, dy)), s - 1 | darker << 1 | int(r.integers(0, 32)) << 3) for dx, dy, s, darker in bits]
        return got + [(128, 128, 6)] * (6 - len(got))                                  # darker by 3: there is none
    some = lambda: crumbs([(r.normal() * 14, r.normal() * 11, 1 + int(r.random() < .25), int(r.integers(0, 3))) for _ in range(r.integers(3, 7))])
    def turning(age, flat):
        """How fast it turns, and how far it has turned at age 0 to lie flat, or edge on, now."""
        rate = int(r.integers(90, 200)); return rate, int(round(((.5 if flat else 0) - age * rate / 25) % 1 * 255))
    def until(age, row):
        """When one that is whole now falls apart."""
        ages = np.linspace(age + .09, 2, 300); s = whole(ages, row); return float(np.interp(-r.random() * s[0], -s, ages))

    seen, rows, share = [], [], dict.fromkeys(beds, 0.0)
    def add(lift, row, throws, m, end, heat, big, turns, bits, age=0.0, middle=None):
        """One tile that is `age` old and at `middle` at the start, or without that not there before its first flight. It lifts off
        after `lift` seconds, and then again and again."""
        up, out_, nx, ny = throws; spare = 9 if middle else min(r.uniform(9, 15), lift - .3)
        rounds = int(min(round(LOOP / (lift + age * AGE if middle else end * AGE + spare)), LOOP // (end * AGE + spare))); T = LOOP / rounds
        rest = min(T - end * AGE, 15 if middle else spare); share[row] += 1 / T; home = bed(row)
        come = way(age, up / 255, out_ / 255, unbell(nx), unbell(ny)); x, y = middle or come
        rows.append([(*fine((rest + (age * AGE if middle else -lift)) / T % 1), rounds), (*fine(m / 2), int(rest * 8)), (*fine(end / 2), b255(heat)),
                     (*fine((x - come[0] + 512) / 2048), up), (*fine((y - come[1] + 512) / 2048), out_), (home + N, row, nx), (ny, *(turns or (0, 0))),
                     (int(big) | bool(turns) << 1 | int(r.random() < .35) << 2 | (middle is None) << 3, 0, 0), *bits])

    for x, y, age, dust in loose:
        up, out_, nx, ny, heat = dice.random(), dice.random(), dice.normal(), dice.normal(), dice.random()
        px = int(round(x + age ** 1.5 * (110 + 190 * out_) + nx * age * 12)); py = int(round(y - age ** 1.7 * (90 + 110 * up) + ny * age * 10))
        row = (y - oy) // 5; throws = b255(up), b255(out_), bell(nx), bell(ny)
        if dust:                                                                       # one that fell apart a moment ago
            part, length = r.uniform(.25, .45), r.uniform(.12, .22); start = age - part * length; spread = 1 - .85 * (1 - part) ** 2; bits = []
            for _ in range(dice.integers(2, 7)):
                dx, dy = int(dice.normal() * 9), int(dice.normal() * 8); s = 2 if dice.random() < .25 else 1
                bits.append(((dx + .5) / spread, (dy + .5) / spread, s, int(dice.integers(0, 3))))
            seen.append((row, throws, start + .04, start + length, heat, False, turning(0, False) if r.random() < .4 else None, crumbs(bits), age, (px, py)))
            continue
        big = dice.random() <= .07; shrink = max(.5, 1.5 - age * .6) if big else max(.25, 1.12 - age * .62)
        wide = max(4, int(18 * shrink) // 2 * 2); high = max(2, wide // 2); flat = bool(age > .30 and dice.random() < .35)
        if flat: high = max(2, high // 3)
        m = until(age, row)
        seen.append((row, throws, m, m + r.uniform(.12, .2), heat, big, turning(age, flat) if flat or r.random() < .4 else None, some(), age, (px + wide // 2, py + high // 2)))
    # They lift off again one by one, or the stream would go in waves. The wallpaper does not show those that lay in the slab or had
    # just gone out: they come first, each in the row that has the fewest.
    clock = FIRST
    for one in sorted(seen, key=lambda one: one[3] - one[8]):
        clock = max(clock, (one[3] - one[8]) * AGE + 9) + 1 / RATE; add(clock, *one)
    for lift in np.arange(5, FIRST, 1 / RATE):
        row = min(share, key=lambda row: share[row] / np.clip(reach(row) / .12, .01, 1)); m = until(-.05, row)
        add(lift, row, (*(int(v) for v in r.integers(0, 256, 2)), bell(r.normal()), bell(r.normal())), m, m + r.uniform(.12, .2), r.random(), r.random() < .07,
            turning(0, False) if r.random() < .6 else None, some())
    rows.sort(key=lambda c: c[5][1])                                                   # near ones cover far ones, as in the wallpaper
    n = points(out, "tiles", [tuple(np.array([c[k][ch] for c in rows]) for ch in range(3)) for k in range(14)])
    return {"tiles": n, "lamps": len(lamps), "births a minute": round(sum(c[0][2] for c in rows) * 60 / LOOP)}
