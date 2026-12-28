"""Small drawings on whole pixels, read from text.

A file holds blocks: "@ NAME", then lines that draw, one after the other, on a square of the file's size. Lines of only
"." "#" "_" are pixels: "#" ink, "_" takes ink away, "." leaves what is there; they start at the last `at X Y` (0 0).
The rest are shapes. In the first five, numbers name pixels; in the others they are the edges between pixels.

  pen X,Y X,Y ...         a line one pixel wide   dot X,Y X,Y ...
  rect X0 Y0 X1 Y1        clear X0 Y0 X1 Y1       box X0 Y0 X1 Y1 [WIDTH]
  disc X Y RADIUS         cut X Y RADIUS          ring X Y RADIUS [WIDTH]
  arc X Y RADIUS FROM TO [WIDTH]                  degrees, clockwise from the right
  orbit X Y RX RY TURN [WIDTH]                    an ellipse, turned
  line X0 Y0 X1 Y1 [WIDTH]                        erase the same
  poly X,Y X,Y ...        hole X,Y X,Y ...
  mirror (left to right)  flip (top to bottom)    turn (half a turn)      quarter (four times)   each adds, nothing is lost
  shift X Y               hollow [WIDTH]          keeps the outline           grow [WIDTH]            one thicker all around
  as NAME [h|v|r|l|o] [X Y]                       another drawing: mirrored, upside down, turned right, left, half a turn
  minus NAME [...]                                takes another drawing away
A name that begins with "_" is only there to be used by others.
"""
import math, re


def disk(n, x, y, rx, ry=None, turn=0):
    a = math.radians(turn); c, s = math.cos(a), math.sin(a); ry = ry or rx
    return shape(n, lambda px, py: (((px - x) * c + (py - y) * s) / rx) ** 2 + (((py - y) * c - (px - x) * s) / ry) ** 2 <= 1)


def shape(n, inside, ss=8):
    """The pixels at least half of which lie inside."""
    at = [(i + .5) / ss for i in range(ss)]
    return {(x, y) for y in range(n) for x in range(n) if 2 * sum(bool(inside(x + a, y + b)) for a in at for b in at) >= ss * ss}


def stroke(n, x0, y0, x1, y1, w):
    dx, dy = x1 - x0, y1 - y0; long = dx * dx + dy * dy
    def inside(x, y):
        t = max(0, min(1, ((x - x0) * dx + (y - y0) * dy) / long)) if long else 0
        return math.hypot(x - x0 - t * dx, y - y0 - t * dy) <= w / 2
    return shape(n, inside)


def polygon(n, points):
    def inside(x, y):
        odd = False
        for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
            if (ay > y) != (by > y) and x < (bx - ax) * (y - ay) / (by - ay) + ax: odd = not odd
        return odd
    return shape(n, inside)


def table(path):
    """The lines "DRAWING: NAME NAME ..." of names.txt and apps.txt as (section, drawing, names)."""
    section = ""
    for line in open(path).read().splitlines():
        line = line.split("//")[0].strip()
        if line.startswith("["): section = line.strip("[]")
        elif ":" in line: drawing, names = line.split(":", 1); yield section, drawing.strip(), names.split()


TURNS = {"": lambda x, y, m: (x, y), "h": lambda x, y, m: (m - x, y), "v": lambda x, y, m: (x, m - y), "o": lambda x, y, m: (m - x, m - y),
         "r": lambda x, y, m: (m - y, x), "l": lambda x, y, m: (y, m - x)}


class Sheet:
    """All drawings of one file, by name, each a set of (x, y)."""
    def __init__(self, n, *paths):
        self.n, self.text, self.done = n, {}, {}
        for path in paths:
            name = None
            for line in open(path).read().splitlines():
                line = line.split("//")[0].rstrip()
                if line.startswith("@"): name = line[1:].strip(); self.text[name] = []
                elif line and name: self.text[name].append(line)
        self.names = [n for n in self.text if n[0] != "_"]

    def __getitem__(self, name):
        if name not in self.done:
            if name not in self.text: raise SystemExit(f"no drawing called {name} on {self.n} by {self.n}")
            self.done[name] = self.draw(name)
        return self.done[name]

    def draw(self, name):
        n, on, at = self.n, set(), [0, 0]
        for line in self.text[name]:
            if re.fullmatch(r"[.#_]+", line):
                if at[0] + len(line) > n or at[1] >= n: raise SystemExit(f"{name}, {n} by {n}: row {at[1]} does not fit: {line}")
                for i, c in enumerate(line):
                    if c != ".": (on.add if c == "#" else on.discard)((at[0] + i, at[1]))
                at[1] += 1; continue
            word, *a = line.split()
            if word in ("as", "minus"):
                how = a[1] if len(a) > 1 and a[1] in TURNS else ""; dx, dy = map(int, a[-2:]) if len(a) > 2 else (0, 0)
                other = {(p[0] + dx, p[1] + dy) for p in (TURNS[how](x, y, n - 1) for x, y in self[a[0]])}
                on = on | other if word == "as" else on - other; continue
            if word in ("poly", "hole"):
                p = polygon(n, [tuple(map(float, q.split(","))) for q in a]); on = on | p if word == "poly" else on - p; continue
            if word in ("pen", "dot"):
                p = [tuple(map(int, q.split(","))) for q in a]
                for (x, y), (u, v) in zip(p, p[1:] if word == "pen" and len(p) > 1 else p):
                    m = max(abs(u - x), abs(v - y), 1); on |= {(x + round((u - x) * i / m), y + round((v - y) * i / m)) for i in range(m + 1)}
                continue
            v = [float(q) for q in a]
            if word == "at": at = [int(v[0]), int(v[1])]
            elif word in ("rect", "clear", "box"):
                x0, y0, x1, y1 = map(int, v[:4]); full = {(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)}; w = int(v[4]) if len(v) > 4 else 2
                if word == "clear": on -= full
                else: on |= full if word == "rect" else {(x, y) for x, y in full if not (x0 + w <= x <= x1 - w and y0 + w <= y <= y1 - w)}
            elif word == "disc": on |= disk(n, *v)
            elif word == "cut": on -= disk(n, *v)
            elif word == "ring": w = v[3] if len(v) > 3 else 2; on |= disk(n, *v[:3]) - disk(n, v[0], v[1], v[2] - w)
            elif word == "orbit": x, y, rx, ry, t = v[:5]; w = v[5] if len(v) > 5 else 2; on |= disk(n, x, y, rx, ry, t) - disk(n, x, y, rx - w, ry - w, t)
            elif word == "arc":
                x, y, r, a0, a1 = v[:5]; w = v[5] if len(v) > 5 else 2
                on |= shape(n, lambda px, py: abs(math.hypot(px - x, py - y) - r) <= w / 2 and (math.degrees(math.atan2(py - y, px - x)) - a0) % 360 <= a1 - a0)
            elif word == "line": on |= stroke(n, *v[:4], v[4] if len(v) > 4 else 2)
            elif word == "erase": on -= stroke(n, *v[:4], v[4] if len(v) > 4 else 2)
            elif word == "mirror": on |= {TURNS["h"](x, y, n - 1) for x, y in on}
            elif word == "flip": on |= {TURNS["v"](x, y, n - 1) for x, y in on}
            elif word == "turn": on |= {TURNS["o"](x, y, n - 1) for x, y in on}
            elif word == "quarter":
                for _ in range(3): on |= {TURNS["r"](x, y, n - 1) for x, y in on}
            elif word in ("hollow", "grow"):
                r = int(v[0]) if v else 2 if word == "hollow" else 1; near = [(i, j) for i in range(-r, r + 1) for j in range(-r, r + 1) if i * i + j * j <= r * r]
                if word == "hollow": on = {(x, y) for x, y in on if any((x + i, y + j) not in on for i, j in near)}
                else: on = {(x + i, y + j) for x, y in on for i, j in near}
            elif word == "shift": on = {(x + int(v[0]), y + int(v[1])) for x, y in on}
            else: raise SystemExit(f"{name}: what is {line!r}?")
        return {(x, y) for x, y in on if 0 <= x < n and 0 <= y < n}


def path(on):
    """The drawing as the shortest closed lines around its pixels, for an SVG's d="..."."""
    edge = {}
    for x, y in sorted(on, key=lambda p: (p[1], p[0])):
        for a, b, other in (((x, y), (x + 1, y), (x, y - 1)), ((x + 1, y), (x + 1, y + 1), (x + 1, y)),
                            ((x + 1, y + 1), (x, y + 1), (x, y + 1)), ((x, y + 1), (x, y), (x - 1, y))):
            if other not in on: edge.setdefault(a, []).append(b)
    out = []
    while edge:
        start = at = next(iter(edge)); way = None; corners = []
        while True:
            nexts = edge[at]
            # Where two pixels touch only at a corner, turn right: they stay two shapes.
            to = nexts[0] if len(nexts) == 1 or way is None else max(nexts, key=lambda p: way[0] * (p[1] - at[1]) - way[1] * (p[0] - at[0]))
            nexts.remove(to)
            if not nexts: del edge[at]
            new = (to[0] - at[0], to[1] - at[1])
            if new != way: corners.append(at)
            way, at = new, to
            if at == start: break
        d = f"M{corners[0][0]} {corners[0][1]}"; x, y = corners[0]
        for a, b in corners[1:]: d += f"h{a - x}" if b == y else f"v{b - y}"; x, y = a, b
        out.append(d + "z")
    return "".join(out)
