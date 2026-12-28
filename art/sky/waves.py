"""Any picture that others.lit() made, for the attractor's shader: its light, and how far along the wave each square lies."""
from parts import *
import others as o

def parts(out):
    idx, _, kept = take_apart(o.ALL[out.name])
    light, sky, phase, swing = (np.asarray(kept[k], np.float64) for k in ("light", "sky", "phase", "swing"))
    level = 7.1 * light ** 1.75; still = w.dither(np.maximum(level, sky) + np.minimum(level, sky) * .2)
    assert not (idx < still).any(); stars = np.where(idx > still, idx, 0).astype(np.uint8)
    # where nothing shines the wave does not matter: one number packs small
    C1, S1, C2, S2 = (byte(np.where(light > .01, f(k * phase) * swing * (1 if k == 1 else swing ** .5), 0) * .5 + .5) for k in (1, 2) for f in (np.cos, np.sin))
    save(out, "light", *fine(light / 2), stars * 32)
    save(out, "ground", *fine(sky / 8), beats() * (stars > 2))
    save(out, "flow", C1, S1, np.full((H, W), round(o.FULL * 16), np.uint8))
    save(out, "flow2", C2, S2)
