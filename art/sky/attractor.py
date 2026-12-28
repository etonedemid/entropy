"""Clifford's map again, and with each point where on the sheets it came from: a phase that runs along the threads."""
from parts import *

FLOW = 7.0                              # radians of phase to a unit of the x a point had before: the waves' length

def parts(out):
    idx, log, kept = take_apart(w.attractor)
    count, full, sky = kept["count"], float(kept["full"]), kept["sky"]
    sums, hist = np.zeros((4, W * H)), np.zeros(W * H * 4)
    for u, v, px, py in w.clifford(np.random.default_rng(1), hist):
        at = (py >> 1) * W + (px >> 1); c, s = np.cos(u * FLOW), np.sin(u * FLOW)
        for k, value in enumerate((c, s, c * c - s * s, 2 * c * s)): sums[k] += np.bincount(at, value, W * H)
    # the mean over each square's points; where there are only a few it means little, and would sparkle
    C1, S1, C2, S2 = (byte(m.reshape(H, W) / (count + 12) * .5 + .5) for m in sums)
    stars = np.zeros((H, W), np.uint8)
    for x, y, level, add in log: stars[y, x] = np.maximum(stars[y, x], level)
    save(out, "light", *fine(np.log1p(count) / full / 2), stars * 32)
    save(out, "ground", *fine(sky / 8), beats() * (stars > 2))
    save(out, "flow", C1, S1, np.full((H, W), round(full * 16), np.uint8))
    save(out, "flow2", C2, S2)
