# Author: etonedemid
"""Turns Valve's own style sheets into ours: the same rules again, with their colors, letters and lines in the manner of
Entropy. So also a screen nobody drew by hand is black with red letters, and after an update of Steam the new rules are
read again. What is drawn by hand (client.css) lies on top.

The inks are --t words, --p what matters, --d notes, --l lines, --x alarm, --g the box itself. Each stands for two colors, and
the browser takes the one for "color-scheme: dark" (red on black) or for "light" (black on pale or red). That setting is
handed down from box to box, so everything inside a chosen row turns black by itself."""
import re

INKS = ":root{color-scheme:dark;" + "".join(f"--{k}:light-dark(var(--e-focus-text),var(--e-{v}));" for k, v in {"t": "text", "p": "pale", "d": "dim", "l": "faint", "x": "bad"}.items()) + "--g:light-dark(var(--e-focus),var(--e-box))}\n"
GROUND, FOCUS, HOT = "color-scheme:dark", "color-scheme:light", "color-scheme:light"
ELSEWHERE = re.compile(r"\.(KeyTheme_|Spectrum|GamepadMode|OSX|LowPerfMode|controller_)")         # keyboard on the screen, Big Picture, other systems
NAMED = {"white": "fff", "black": "000", "red": "f00", "gray": "808080", "grey": "808080", "silver": "c0c0c0", "orange": "ffa500", "green": "008000", "wheat": "f5deb3", "purple": "800080", "blue": "00f", "yellow": "ff0",
         "dodgerblue": "1e90ff", "lightgray": "d3d3d3", "lightgrey": "d3d3d3", "darkgray": "a9a9a9", "transparent": "0000", "gold": "ffd700", "pink": "ffc0cb", "brown": "a52a2a", "lime": "0f0", "aqua": "0ff", "cyan": "0ff", "navy": "000080", "teal": "008080"}
COLOR = re.compile(r"#[0-9a-fA-F]{3,8}\b|rgba?\([^()]*\)|hsla?\([^()]*\)|(?<![\w-])(?:" + "|".join(NAMED) + r")(?![\w(-])")
KEEP = {"inherit", "unset", "initial", "revert", "currentcolor", "none", "auto"}
PART = re.compile(r";(?![^(]*\))")                                        # between declarations, not inside url(data:...;base64)


def color(word):
    """(red, green, blue, how opaque), each 0 to 1, or None for what is no plain color."""
    word = NAMED.get(word, word)
    if word.startswith("#") or word in NAMED.values():
        h = word.lstrip("#"); h = "".join(c * 2 for c in h) if len(h) < 6 else h
        v = [int(h[i:i + 2], 16) / 255 for i in range(0, len(h) - 1, 2)]; return (*v[:3], v[3] if len(v) > 3 else 1.)
    n = re.findall(r"-?[\d.]+%?", word)
    if word.startswith("rgb") and len(n) >= 3 and "from" not in word:
        v = [float(x.rstrip("%")) / (100 if x.endswith("%") else 255 if i < 3 else 1) for i, x in enumerate(n[:4])]; return (*v[:3], v[3] if len(v) > 3 else 1.)
    if word.startswith("hsl") and len(n) >= 3:
        from colorsys import hls_to_rgb
        v = [float(x.rstrip("%")) for x in n[:4]]; return (*hls_to_rgb(v[0] % 360 / 360, v[2] / 100, v[1] / 100), v[3] / (100 if n[3].endswith("%") else 1) if len(v) > 3 else 1.)


def light(c): return .3 * c[0] + .59 * c[1] + .11 * c[2]
def hue(c): return max(c[:3]) - min(c[:3])


def ink(c):
    """The ink for letters, icons and marks of this color."""
    if c is None: return None
    if c[3] < .05: return "transparent"
    seen = light(c) * c[3]
    if hue(c) >= .33: return "var(--x)" if c[0] > .7 and c[1] < .45 and c[2] < .45 else "var(--p)"
    return "var(--t)" if seen >= .66 or light(c) < .2 else "var(--d)"


def line(c): return None if c is None else "transparent" if c[3] < .1 or light(c) < .1 and hue(c) < .1 else "var(--p)" if hue(c) >= .33 or light(c) * c[3] > .8 else "var(--l)"


def ground(value, thin, over):
    """What a background becomes: (color, the inks that go with it). `thin`: it draws a line; `over`: the pointer is on it."""
    found = [c for c in map(color, COLOR.findall(value)) if c]
    if not found: return None
    c = tuple(sum(x[i] for x in found) / len(found) for i in range(4)); most = max(x[3] for x in found)
    if thin: return ("transparent", "") if c[3] < .05 else (line(c), "")
    if over and most > .03: return "var(--e-focus)", FOCUS
    if c[3] < .35: return "transparent", ""
    if hue(c) >= .33 and max(c[:3]) > .4: return "var(--e-hot)", HOT
    return ("var(--e-focus)", FOCUS) if light(c) * c[3] >= .62 else ("var(--e-box)", GROUND)


def lengths(value): return [float(n) for n in re.findall(r"(-?[\d.]+)px", value)]


def split(selector): return re.split(r",(?![^()]*\))", selector)


def rule(selector, body, scroll=re.compile(r"::-webkit-scrollbar|::-webkit-calendar|::-webkit-media"), over=re.compile(r":hover(?:::?[\w-]+)?$")):
    """The declarations that go on top of one of Valve's rules: (plain ones, those Valve marked important)."""
    if scroll.search(selector): return "", ""
    out = {False: [], True: []}; said = [d.partition(":")[::2] for d in PART.split(body) if ":" in d]
    said = [(k.strip(), v.strip()) for k, v in said]; hover = all(over.search(s) for s in split(selector))
    thin = any(k in ("height", "width", "max-height", "max-width") and 0 < (lengths(v) or [9])[0] <= 3 and re.fullmatch(r"[\d.]+px(?:!important)?", v) for k, v in said)
    for k, v in said:
        loud = v.endswith("!important"); v = v[:-10].strip() if loud else v; low = v.lower(); put = out[loud].append
        if k.startswith("--"):
            if not COLOR.search(v) or "url(" in v or "from var" in v: continue
            if "gradient" in v or re.search(r"back|bg|surface|track|dull|grey", k): g = ground(v, False, False); g and put(f"{k}:{g[0]}")
            elif re.search(r"border|outline|line|divider|separator", k): put(k + ":" + COLOR.sub(lambda m: line(color(m[0])) or m[0], v))
            else: put(k + ":" + COLOR.sub(lambda m: ink(color(m[0])) or m[0], v))
        elif k in ("color", "fill", "stroke", "caret-color", "-webkit-text-fill-color", "text-decoration-color"):
            if low in KEEP or "var(" in v: put(f"{k}:{v}")
            elif c := color(v): put(f"{k}:{ink(c) if not (k == '-webkit-text-fill-color' and c[3] < .05) else 'currentColor'}")
        elif k in ("background", "background-color", "background-image"):
            if "url(" in v: continue
            if "text" in low.split(): put("background:none"); continue
            if low in ("none", "0 0", "transparent", "#0000", "unset", "initial", "inherit"):
                if k != "background-image": put("background-color:" + ("inherit" if low == "inherit" else "transparent"))
                continue
            if "var(" in v and not COLOR.search(v): put(f"{k}:{v}"); continue
            g = ground(v, thin, hover)
            if not g: continue
            if "gradient" in v: put("background-image:none")
            if k != "background-image" or g[0] != "transparent":
                put("background-color:" + g[0]); g[1] and put(g[1])
                # What lies in a red or pale box wears black: said here, because a color handed down was settled outside the box.
                if g[1] in (FOCUS, HOT) and not any(name == "color" for name, _ in said): put("color:var(--t)")
        elif re.fullmatch(r"border(-(top|bottom|left|right|inline|block)(-(start|end))?)?(-color)?", k) or k in ("outline", "outline-color"):
            if low in KEEP or re.match(r"0(px)?\b", low): continue
            c = COLOR.search(v)
            if "var(" in v or not c: k.endswith("-color") and put(f"{k}:{v}"); continue
            put(f"{k.removesuffix('-color')}-color:{line(color(c[0])) or v}")
        elif k == "font-size":
            m = re.match(r"([\d.]+)(px|pt|em|rem)?$", low)
            if low == "0" or low.startswith("0px"): continue
            n = float(m[1]) * {"px": 1, "pt": 4 / 3, "em": 16, "rem": 16, None: 0}[m[2]] if m else 16
            put(f"font-size:{'64px' if n >= 60 else '32px' if n >= 27 else '16px'}")
        elif k == "line-height":
            m = re.match(r"([\d.]+)px$", low)
            if m and float(m[1]) < 16: put("line-height:16px")
        elif k == "opacity":
            m = re.match(r"([\d.]+)$", low)
            if m and .26 < float(m[1]) < 1: put("opacity:1")
        elif k == "text-transform" and low in ("uppercase", "capitalize"): put("text-transform:lowercase")
        elif k in ("mask", "mask-image", "-webkit-mask", "-webkit-mask-image") and "gradient" in v and "url(" not in v: put(f"{k}:none")
    return tuple(";".join(d.split(";") and "!important;".join(d.split(";")) + "!important" for d in out[b]) for b in (False, True))


def paint(sheets, rules):
    """All sheets, repainted. `rules` splits a sheet into (selector, declarations, @-rules around it)."""
    layers = {False: [], True: []}
    for css in sheets:
        for selector, body, around in rules(css):
            if "@keyframes" in around or selector.startswith("@"): continue
            if ELSEWHERE.search(selector): selector = ",".join(x for x in split(selector) if not ELSEWHERE.search(x))
            if not selector: continue
            made = rule(selector, body); around = around.replace("@layer reset", "").strip()
            for loud in (False, True):
                if made[loud]: layers[loud].append(f"{around}{{{selector}{{{made[loud]}}}}}" if around else f"{selector}{{{made[loud]}}}")
    return INKS + "@layer loud{" + "\n".join(layers[True]) + "}\n@layer plain{" + "\n".join(layers[False]) + "}\n"
