"""The waves of the early universe, baked over the whole sphere in eight groups that each ring at their own pace, and what
stands round the oval."""
from parts import *

GW, GH = 768, 384                       # one map of the sphere, longitude by latitude
BANDS = ((90, 1), (260, 3), (320, 2), (260, 2))     # first_light()'s four sizes of waves, and into how many groups each falls

def parts(out):
    idx, log, kept = take_apart(w.first_light)
    cx, cy, a, b = kept["oval"]; ks, amps, phase, sigma = kept["waves"]
    # which group a wave is in: within its band by length, the longer the slower
    group, start, g = np.zeros(len(ks), int), 0, 0
    for n, into in BANDS:
        for part in np.array_split(start + np.argsort(np.linalg.norm(ks[start:start + n], axis=1)), into): group[part] = g; g += 1
        start += n
    pick_ = np.eye(g, dtype=np.float32)[group] * (amps / sigma)[:, None].astype(np.float32)
    lon = ((np.arange(GW, dtype=np.float32) + .5) / GW * 2 - 1) * np.float32(np.pi)
    lat = ((np.arange(GH, dtype=np.float32) + .5) / GH - .5) * np.float32(np.pi)
    A, B = np.zeros((2, GH, GW, g), np.float32)
    for j in range(0, GH, 8):
        la, lo = np.broadcast_arrays(lat[j:j + 8, None], lon[None])
        p = np.stack([np.cos(la) * np.sin(lo), np.sin(la), np.cos(la) * np.cos(lo)], -1).reshape(-1, 3)
        th = p @ ks.T + phase
        A[j:j + 8] = (np.cos(th) @ pick_).reshape(-1, GW, g); B[j:j + 8] = (-np.sin(th) @ pick_).reshape(-1, GW, g)   # turned by 90 degrees
    # A0 B0 A1 B1 .. three to a picture, the six pictures one under another, a column more each side: longitude goes round
    maps = np.stack([A, B], -1).reshape(GH, GW, 2 * g); top = float(np.abs(maps).max())
    # The broadest waves would dim and brighten the whole sphere: each map gives up its mean over the sphere, and the mean
    # the still picture has is kept for good, in the seventeenth place.
    area = np.cos(lat)[:, None, None]; mean = (maps * area).sum((0, 1)) / (area.sum() * GW)
    maps = np.concatenate([maps - mean, np.full((GH, GW, 1), mean[0::2].sum(), np.float32), np.zeros((GH, GW, 1), np.float32)], 2)
    tall = np.concatenate([np.clip(np.round(maps[..., i:i + 3] * 64 + 128), 0, 255).astype(np.uint8) for i in range(0, 18, 3)], 0)
    Image.fromarray(np.pad(tall, ((0, 0), (1, 1), (0, 0)), mode="wrap"), "RGB").save(out / "waves.png", optimize=True)
    # what stands still: the picture, its stars' beats, and in blue 255 for the sphere or the number of the tick plus one
    X, Y = (xx + .5 - cx) / a, (cy - yy - .5) / b
    mark = np.where((X * X + Y * Y <= 1) & (np.abs(np.hypot(X, Y) - 1) * b >= .75), 255, 0).astype(np.uint8)
    for k in range(72):
        t = np.radians(k * 5)
        for d in range(8, 18): mark[int(cy - (b + d) * np.sin(t)), int(cx + (a + d) * np.cos(t))] = k + 1
    star = np.zeros((H, W), bool); star[log[0][1], log[0][0]] = True      # the first squares put on it are the stars
    save(out, "fixed", idx.astype(np.uint8) * 32, np.where(star, beats(), 1), mark)
    return {"largest": round(top, 2)}                                     # must stay under 127 / 64
