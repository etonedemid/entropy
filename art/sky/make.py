#!/usr/bin/env python3
"""Takes the wallpapers apart so that the shell can move them: python3 make.py OUT [NAME..]. `art/build sky` runs it.
Writes OUT/NAME/*.png, the pictures the shaders in pkgs/entropy-hud/src/sky read, OUT/noise.png and OUT/ramps.json.
"""
import importlib, json, pathlib, sys, time
sys.path.append(str(pathlib.Path(__file__).resolve().parent.parent))
from parts import *

ALL = {"galaxy": "galaxy", "event-horizon": "horizon", "loose-tiles": "tiles", "blackout": "blackout",
       "first-light": "first_light", "attractor": "attractor",
       **dict.fromkeys(("pinwheel", "barred", "sombrero", "halo"), "spiral"), "giant": "giant",
       **dict.fromkeys(("veil", "orbits", "web", "remnant", "discharge", "aurora", "eclipse", "nebula", "circuit", "sea"), "waves")}

if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    out = pathlib.Path(sys.argv[1]); names = sys.argv[2:] or list(ALL); out.mkdir(parents=True, exist_ok=True)
    if len(sys.argv) == 2:
        rank = np.floor(w.bluenoise() * 4096).astype(np.uint16); save(out, "noise", rank >> 8, rank & 255)
        (out / "ramps.json").write_text(json.dumps({t: ramp.split() for t, ramp in w.RAMPS.items()}, indent=1) + "\n")
    for n in names:
        t = time.time(); (out / n).mkdir(exist_ok=True); said = importlib.import_module(ALL[n]).parts(out / n)
        print(f"{n}: {time.time() - t:.0f} s {said or ''}", flush=True)
