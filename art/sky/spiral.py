"""The galaxies of others.py as galaxy.py takes the first one apart: the disk from above, its stars, and what does not turn."""
from parts import *
import others as o

def parts(out):
    s = o.SPIRALS[out.name]; idx, log, kept = take_apart(o.ALL[out.name]); a = np.radians(s["lean"]); cx, cy = s["at"]
    S, reach = 1720, 430.0
    v, u = np.mgrid[:S, :S].astype(np.float32); u, v = ((q + .5) / S * 2 * reach - reach for q in (u, v))
    R, _, light, dust, _ = o.DISKS[out.name](u, v); inside = R < s["reach"]
    save(out, "disk", byte((1 - np.exp(-1.25 * light)) * inside), byte(dust * inside))
    r = np.random.default_rng(6); R, A, L, B = [], [], [], []
    for x, y, level, add in log[:kept["turning"]]:
        _, _, u, v = o.seen_flat(s, x + r.random(len(x)) - .5, y + r.random(len(y)) - .5)
        level = np.broadcast_to(level, x.shape); R.append(np.hypot(u, v)); A.append(np.arctan2(v, u)); L.append(np.where(add, level, level + 8)); B.append(r.integers(0, 256, len(x)))
    R, A, L, B = (np.concatenate(q) for q in (R, A, L, B)); ok = R < 511; R, A, L, B = R[ok], A[ok], L[ok], B[ok]
    n = points(out, "stars", [(*fine(R / 512), L.astype(np.uint8) * 16), (*fine(A / (2 * np.pi) % 1), B.astype(np.uint8))])
    fixed = np.zeros((H, W), int)
    for x, y, level, add in log[kept["turning"]:]: fixed[y, x] = np.maximum(fixed[y, x], level)
    save(out, "fixed", fixed.astype(np.uint8) * 32, beats() * (fixed > 2), byte(kept["sky"] / 4))
    return {"stars": n}
