#!/usr/bin/env python3
"""The picture a theme shows of itself in the picker: python3 previews.py THEMES PICTURES [NAME..]. `art/build previews`
runs it. THEMES holds the colors and gets the previews, PICTURES holds the wallpapers and the Entropy theme.
Its first wallpaper, a terminal in its colors and the bar. The bar is cut out of the Entropy theme's own preview, which is a
picture of the real desktop and is never written here. Every other theme is.
"""
import pathlib, re, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import galaxy, wallpapers

HERE = pathlib.Path(__file__).resolve().parent
FONTS = [pathlib.Path("/usr/share/fonts/entropy"), HERE.parent / "pkgs/entropy-look/files/usr/share/fonts/entropy", HERE]
W, H = 1920, 1080
rgb = lambda c: tuple(int(c[i:i + 2], 16) for i in (1, 3, 5))
mix = lambda a, b, k: tuple(round(x + (y - x) * k) for x, y in zip(a, b))

def colors(theme):
    c = {k: rgb(v) for k, v in re.findall(r'^(\w+)\s*=\s*"(#[0-9a-fA-F]{6})"', (theme / "colors.toml").read_text(), re.M)}
    c.setdefault("orange", c["yellow"]); c.setdefault("brown", mix(c["orange"], (0, 0, 0), .5)); return c          # as entropy-theme fills them

def bar(own, c, ramp):
    """The three islands of the bar, each color of the Entropy theme changed for what stands in its place."""
    a = np.asarray(Image.open(own / "preview.png").convert("RGB")); line = c["selection"]
    to = {"#040202": c["darker_background"], "#ffe8e0": c["bright_foreground"], "#a83c3a": mix(c["foreground"], c["darker_background"], .35), "#5c1f22": line,
          "#ff6a60": c["foreground"], "#d92323": c["accent"], "#e01414": ramp[5], "#930e0e": ramp[4], "#5c1316": ramp[3], "#301112": ramp[2]}
    def island(x0, x1):
        cut = a[1040:1074, x0:x1]; out = np.zeros((*cut.shape[:2], 4), np.uint8); out[4:] = (*c["darker_background"], 255)
        for old, new in to.items(): out[(cut == rgb(old)).all(2) & ((np.arange(34)[:, None] >= 4) | (old == "#5c1f22"))] = (*new, 255)
        return out
    return [(10, np.concatenate([island(10, 262), island(303, 345)], 1)), (935, island(935, 985)), (1524, island(1524, 1910))]

def preview(themes, pictures, name):
    d = themes / name; c = colors(d); ramp = [rgb(x) for x in wallpapers.RAMPS[name].split()]
    still = sorted((pictures / name / "backgrounds").glob("0*-*.png"))[0]; im = Image.open(still).convert("RGB").resize((W, H), Image.NEAREST); p = ImageDraw.Draw(im); p.fontmode = "1"
    def font(face, size): return ImageFont.truetype(str(next(f / face for f in FONTS if (f / face).exists())), size)
    text, bold = font("EntropyMono-Regular.ttf", 20), font("EntropyMono-Bold.ttf", 20)
    x0, y0, x1, y1 = 58, 88, 942, 552; p.rectangle((x0, y0, x1 - 1, y1 - 1), c["background"], c["accent"], 2)
    # the mark, in the colors of the wallpapers
    n, k = 28, 10; g = galaxy.small(n) if n <= 32 else galaxy.levels(n); mx, my = x0 + 68, y0 + 82
    for y, row in enumerate(g):
        for x, l in enumerate(row):
            if l: p.rectangle((mx + x * k, my + y * k, mx + x * k + k - 1, my + y * k + k - 1), ramp[min(l + 1, 7)])
    tx, ty, step = x0 + 412, y0 + 50, 22
    def say(line, *parts, at=0):
        x = tx + at * 10
        for word, color, *b in parts: p.text((x, ty + line * step), word, color, bold if b else text); x += 10 * len(word)
    title = name.replace("-", " "); p.rectangle((tx, ty - 1, tx + 10 * (len(title) + 2) - 1, ty + 20), c["accent"])
    say(0, (f" {title} ", c["background"], 1))
    rows = [("OS", "Entropy"), ("Desktop", "Hyprland"), ("Terminal", "foot"), ("Font", "Entropy Mono")]
    for i, (a, b) in enumerate(rows): say(2 + i, (f"{a:<10}", c["accent"]), (b, c["foreground"]))
    f, m = c["foreground"], c["dark_foreground"]
    code = [[("# after Boltzmann", m)], [("def ", c["magenta"]), ("entropy", c["blue"]), ("(", f), ("states", c["orange"]), ("):", f)],
            [("    k ", f), ("=", c["cyan"]), (" 1.380649e-23", c["yellow"])], [("    return ", c["magenta"]), ("k ", f), ("* ", c["cyan"]), ("log", c["blue"]), ("(states)", f)], [("print", c["blue"]), ("(", f), ('"done"', c["green"]), (")", f)]]
    for i, parts in enumerate(code): say(7 + i, *parts)
    for i, key in enumerate(("red", "orange", "yellow", "green", "cyan", "blue", "magenta", "brown")):
        x = tx + i * 40; p.rectangle((x, ty + 13 * step, x + 39, ty + 13 * step + 19), c[key]); p.rectangle((x, ty + 13 * step + 20, x + 39, ty + 13 * step + 39), c.get("bright_" + key, c[key]))
    say(15, ("$ ", c["accent"], 1)); p.rectangle((tx + 20, ty + 15 * step + 2, tx + 29, ty + 15 * step + 19), c["foreground"])
    for x, cut in bar(pictures / "entropy", c, ramp): tile = Image.fromarray(cut, "RGBA"); im.paste(tile, (x, 1040), tile)
    im = im.quantize(64, Image.MEDIANCUT, dither=Image.NONE) if len(im.getcolors(1 << 20)) > 255 else im.convert("P", palette=Image.ADAPTIVE, colors=256)
    im.save(d / "preview.png", optimize=True)

if __name__ == "__main__":
    if len(sys.argv) < 3: sys.exit(__doc__)
    themes, pictures = map(pathlib.Path, sys.argv[1:3])
    for name in sys.argv[3:] or [n for n in wallpapers.RAMPS if n != "entropy"]:
        if name == "entropy": sys.exit("the Entropy theme's preview is a picture of the real desktop; previews.py does not draw it")
        preview(themes, pictures, name)
