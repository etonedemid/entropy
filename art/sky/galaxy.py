from parts import *

def parts(out):
    """The disk seen from above, the stars in it by radius and angle, and what does not turn with it."""
    idx, log, kept = take_apart(w.galaxy)
    cx, cy, lean, flat = 584, 258, np.radians(-21), .55
    S, reach = 1720, 430.0
    v, u = np.mgrid[:S, :S].astype(np.float32); u, v = ((a + .5) / S * 2 * reach - reach for a in (u, v))
    R, *_, light, dust = w.galaxy_disk(u, v)
    save(out, "disk", byte(1 - np.exp(-1.25 * light)), byte(dust))
    turning, still = log[:kept["turning"]], log[kept["turning"]:]
    r = np.random.default_rng(6)
    R, A, L, B = [], [], [], []
    for x, y, level, add in turning:
        x = x + r.random(len(x)); y = y + r.random(len(y)); dx, dy = x - cx, y - cy
        a = dx * np.cos(lean) + dy * np.sin(lean); b = (-dx * np.sin(lean) + dy * np.cos(lean)) / flat
        R.append(np.hypot(a, b)); A.append(np.arctan2(b, a)); L.append(np.where(add, level, level + 8)); B.append(r.integers(0, 256, len(x)))
    R, A, L, B = (np.concatenate(a) for a in (R, A, L, B))
    n = points(out, "stars", [(*fine(R / 512), L.astype(np.uint8) * 16), (*fine(A / (2 * np.pi) % 1), B)])
    fixed = w.dither(kept["other"])
    for x, y, level, add in still: fixed[y, x] = np.clip(fixed[y, x] + level, 0, 7) if add else np.maximum(fixed[y, x], level)
    save(out, "fixed", fixed.astype(np.uint8) * 32, beats() * (fixed > 2), byte(kept["sky"] / 4))
    return {"stars": n}
