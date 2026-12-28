"""The world with rings: which place of the ball and of the rings every square shows, their light, and their maps."""
from parts import *
import others as o

def two(a, b):
    """Two numbers from 0 to 1 in three bytes, 12 bits each."""
    a, b = (np.clip(np.floor(np.asarray(q, np.float64) * 4096), 0, 4095).astype(np.uint32) for q in (a, b))
    return a >> 4, (a & 15) << 4 | b >> 8, b & 255

def parts(out):
    idx, _, k = take_apart(o.giant); (near, far), whole = o.GIANT["rings"], 2 * np.pi
    save(out, "ball", *(np.where(k["ball"], v, 0) for v in two(k["lon"] / whole % 1, k["lat"] / np.pi + .5)))
    seen = (k["rq"] > near) & (k["rq"] < far) & (k["rlight"] > 0)
    save(out, "ring", *(np.where(seen, v, 0) for v in two(k["ra"] / whole % 1, (k["rq"] - near) / (far - near))))
    bright, thick = o.giant_ring(k["rq"]); front = k["rlight"]
    still = w.dither(o.giant_level(o.giant_cloud(k["lon"], k["lat"]), k["light"], k["ball"], o.giant_grain(k["ra"], k["rq"]) * bright * front, thick * (front > 0), k["sky"]))
    stars = np.where(idx > still, idx, 0).astype(np.uint8)
    save(out, "shine", byte(k["light"]), byte(front), k["ball"] * np.uint8(255))
    save(out, "fixed", stars * 32, beats() * (stars > 2), byte(k["sky"] / 8))
    lon, lat = np.meshgrid((np.arange(-1, 1025) + .5) / 1024 * whole, ((np.arange(512) + .5) / 512 - .5) * np.pi); save(out, "clouds", byte(o.giant_cloud(lon, lat) / 1.25))
    q = near + (np.arange(2048) + .5) / 2048 * (far - near); bright, thick = o.giant_ring(q); save(out, "rings", *(a[None] for a in fine(bright / 1.5)), byte(thick)[None])
    a, q = np.meshgrid((np.arange(1024) + .5) / 1024 * whole, near + (np.arange(o.LANES) + .5) / o.LANES * (far - near)); save(out, "grain", byte((o.giant_grain(a, q) - .7) / .6))
