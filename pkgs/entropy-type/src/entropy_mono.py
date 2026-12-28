"""Entropy Mono: the start-up console's letters, and every icon, as whole pixels. One font for the whole system.

    entropy_mono.py TERMINUS_FOLDER NERD.ttf ENTROPY.ttf ICONS.txt OUT_FOLDER SYMBOLS.ttf...

What one file holds:
  - letters traced from the 20 px drawing, so 20, 40, 60 px come out exact everywhere, web pages included;
  - the original drawings for 12, 14, 16, 18, 20, 22, 24, 28 and 32 px, for programs that take bitmaps;
  - symbols the console font lacks, cut to the same pixels: arrows, stars, braille and the rest of a terminal's needs;
  - every Nerd Fonts icon at its usual code point, cut to 20 by 20 pixels (two cells), and over those the system's own
    icons, drawn by hand in ICONS.txt.

Letters: Terminus Font (Dimitar Toshkov Zhekov, SIL OFL 1.1; the license reserves the name, hence the new one).
Symbols: JetBrains Mono, Noto Sans Symbols, Symbols 2 and Math (all OFL 1.1). Icons: Nerd Fonts' sets and Omarchy's
(MIT), see LICENSES.txt.
Regular is the console's own weight, the heavier Terminus. Bold has the same drawings: on a console bold means brighter,
not fatter. Light is the thin Terminus.
"""
import copy, os, pathlib, re, sys
from fontTools.ttLib import TTFont, newTable
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib.tables import E_B_L_C_ as eblc
from fontTools.ttLib.tables.BitmapGlyphMetrics import SmallGlyphMetrics
from fontTools.ttLib.tables.E_B_D_T_ import ebdt_bitmap_format_1
from PIL import Image, ImageDraw, ImageFont

ter, nerd, entropy, icons_file, out, *symb = (pathlib.Path(a) for a in sys.argv[1:])
SIZES = [12, 14, 16, 18, 20, 22, 24, 28, 32]
ICON_SIZES = [16, 24, 32]                   # icons are cut again at these; other sizes scale the 20 px drawing
BASE, W, U = 20, 10, 64                     # outlines come from the 20 px drawing; 64 units a pixel, 1280 an em
FAMILY = "Entropy Mono"


def unpack(g):
    """Set pixels of a bitmap glyph, x from its origin and y up from the base line."""
    m = g.metrics; rb = (m.width + 7) // 8; on = set()
    for r in range(m.height):
        row = g.imageData[r * rb:(r + 1) * rb]
        for c in range(m.width):
            if row[c >> 3] >> (7 - (c & 7)) & 1: on.add((m.BearingX + c, m.BearingY - 1 - r))
    return on


def outlines(on):
    """Closed paths around the set pixels, clockwise outside and counterclockwise in holes, corners only."""
    edge = {}
    for x, y in sorted(on):
        for a, b, n in (((x, y), (x, y + 1), (x - 1, y)), ((x, y + 1), (x + 1, y + 1), (x, y + 1)),
                        ((x + 1, y + 1), (x + 1, y), (x + 1, y)), ((x + 1, y), (x, y), (x, y - 1))):
            if n not in on: edge.setdefault(a, []).append(b)
    paths = []
    while edge:
        start = next(iter(edge)); at = start; d = None; path = []
        while True:
            nexts = edge[at]
            # Where two pixels touch only at a corner, turn right, which keeps them separate shapes.
            to = nexts[0] if len(nexts) == 1 or d is None else min(nexts, key=lambda p: d[0] * (p[1] - at[1]) - d[1] * (p[0] - at[0]))
            nexts.remove(to)
            if not nexts: del edge[at]
            nd = (to[0] - at[0], to[1] - at[1])
            if nd != d: path.append(at)
            d, at = nd, to
            if at == start: break
        if len(path) > 2 and (path[0][0] == path[1][0] == path[-1][0] or path[0][1] == path[1][1] == path[-1][1]): path.pop(0)
        paths.append(path)
    return paths


def read_icons(path, asc):
    """Blocks of "@ NAME CODEPOINT [CODEPOINT ...]" and 20 rows of 20 characters: '#' is ink, anything else is not."""
    found, name, codes, rows = {}, None, [], []
    def close():
        if name is None: return
        if len(rows) != 20 or any(len(r) > 20 for r in rows): sys.exit(f"{path}: icon '{name}' is {len(rows)} rows, longest {max(map(len, rows), default=0)}; it must be 20 by 20")
        ink = {(x, asc - 1 - y) for y, r in enumerate(rows) for x, ch in enumerate(r) if ch == "#"}
        for c in codes: found[c] = ink
    for line in path.read_text().splitlines() if path.exists() else []:
        if m := re.fullmatch(r"@ (\S+)((?: [0-9a-fA-F]{4,6})*)", line.rstrip()):
            close(); name, codes, rows = m[1], [int(c, 16) for c in m[2].split()], []
        elif name is not None and line.strip() and not line.startswith("//"): rows.append(line.rstrip())
    close(); return found


class Cutter:
    """Cuts outline glyphs to whole pixels."""
    def __init__(self, path): self.path, self.face, self.fonts = path, TTFont(path), {}; self.cmap = self.face.getBestCmap(); self.em = self.face["head"].unitsPerEm; self.glyf = self.face["glyf"]
    def font(self, size):
        if size not in self.fonts: self.fonts[size] = ImageFont.truetype(str(self.path), size)
        return self.fonts[size]
    def box(self, c):
        g = self.glyf[self.cmap[c]]
        return None if g.numberOfContours == 0 else (g.xMin, g.yMin, g.xMax, g.yMax)
    def cut(self, c, size):
        """Pixels of a glyph, y up from the base line, x from its origin."""
        im = Image.new("1", (160, 160), 0); d = ImageDraw.Draw(im); d.fontmode = "1"
        d.text((40, 100), chr(c), font=self.font(size), fill=1, anchor="ls")
        px = im.load(); b = im.getbbox()
        return {(x - 40, 99 - y) for y in range(b[1], b[3]) for x in range(b[0], b[2]) if px[x, y]} if b else set()
    def fit(self, c, w, h, scale=None):
        """The glyph no larger than w by h, at `scale` pixels an em if that fits."""
        b = self.box(c)
        if not b: return set()
        size = min(w * self.em / max(1, b[2] - b[0]), h * self.em / max(1, b[3] - b[1]), scale or 1e9)
        for _ in range(12):
            on = self.cut(c, round(size, 2))
            if not on: return on
            xs, ys = [x for x, _ in on], [y for _, y in on]
            if max(xs) - min(xs) < w and max(ys) - min(ys) < h: return on
            size -= .5
        return on


def centered(on, w, h, bottom):
    if not on: return on
    xs, ys = [x for x, _ in on], [y for _, y in on]
    dx = (w - (max(xs) - min(xs) + 1)) // 2 - min(xs); dy = bottom + (h - (max(ys) - min(ys) + 1)) // 2 - min(ys)
    return {(x + dx, y + dy) for x, y in on}


SETS = [(0xE000, 0xE00A), (0xE200, 0xE2A9), (0xE300, 0xE3E3), (0xE5FA, 0xE6B7), (0xE700, 0xE8EF), (0xEA60, 0xEC1E), (0xED00, 0xF2FF), (0xF300, 0xF381), (0xF400, 0xF533), (0xF0001, 0xF1AF0)]


def cut_icons(n, o, size, desc):
    """Every Nerd Fonts icon in a square of `size` pixels, sets keeping their icons' relative sizes."""
    done = {}
    for a, b in SETS:
        codes = [c for c in n.cmap if a <= c <= b and n.box(c)]
        if not codes: continue
        spans = sorted(max(n.box(c)[2] - n.box(c)[0], n.box(c)[3] - n.box(c)[1]) for c in codes)
        full = (size - size // 10) * n.em / spans[int(len(spans) * .9)]        # nine in ten icons fill 18 of 20 pixels
        for c in codes: done[c] = centered(n.fit(c, size, size, full), size, size, -desc)
    for c in (c for c in o.cmap if 0xE900 <= c <= 0xE9FF and o.box(c)): done[c] = centered(o.fit(c, size - size // 10, size - size // 10), size, size, -desc)
    # Powerline's shapes fill one cell exactly, or the line between two colors shows.
    w = size // 2
    for c in (c for c in n.cmap if 0xE0A0 <= c <= 0xE0D7 and n.box(c)):
        b = n.box(c); im = Image.new("1", (400, 800), 0); d = ImageDraw.Draw(im); d.fontmode = "1"; s = 800 * n.em / (b[3] - b[1])
        d.text((200, 400), chr(c), font=n.font(round(s, 1)), fill=1, anchor="mm"); bb = im.getbbox()
        if not bb: continue
        im = im.crop((bb[0], 0, bb[2], 800)).convert("L").resize((w, size), Image.Resampling.BOX); px = im.load()
        done[c] = {(x, size - desc - 1 - y) for y in range(size) for x in range(w) if px[x, y] >= 128}
    return done


def symbols(have, n, s, size, desc):
    """One-cell characters the console font lacks."""
    w, done = size // 2, {}
    natural = w / (n.face["hmtx"][n.cmap[0x61]][0] / n.em)
    for c in n.cmap:
        if c < 0x20 or c in have or 0xE000 <= c <= 0xF8FF or c >= 0x1F000: continue
        on = n.cut(c, round(natural, 2)); xs = [x for x, _ in on]
        if on and min(xs) >= -1 and max(xs) <= w: done[c] = {(min(max(x, 0), w - 1), y) for x, y in on}
        elif not on: done[c] = on
    for f in s:
        for c in f.cmap:
            if c in have or c in done or not (0x2190 <= c <= 0x2BFF or c == 0x203B): continue
            done[c] = centered(f.fit(c, w, round(size * .7), size * .8), w, round(size * .7), 0)
    if 0x23BF not in have:                  # the elbow under a command's name runs the full height of the line
        t = max(1, size // 10); x0, y0 = w // 2 - t, size // 2 - desc - t
        done[0x23BF] = {(x0 + i, y) for i in range(t) for y in range(y0, size - desc)} | {(x, y0 + j) for x in range(x0, w) for j in range(t)}
    dot, gap = max(2, w * 3 // 10), w // 2
    for v in range(256):                    # braille, as square dots: graphs in terminals are made of them
        at = [(0, 0), (0, 1), (0, 2), (1, 0), (1, 1), (1, 2), (0, 3), (1, 3)]
        on = {(gx * gap + (gap - dot) // 2 + x, size - desc - 1 - (gy * (size // 4) + (size // 4 - dot) // 2 + y)) for i, (gx, gy) in enumerate(at) if v >> i & 1 for x in range(dot) for y in range(dot)}
        done[0x2800 + v] = on
    return {c: {(x, y) for x, y in on if -desc <= y < size - desc} for c, on in done.items() if c not in have}


def pack(on, adv):
    if not on: on = {(0, 0)}; blank = True
    else: blank = False
    xs, ys = [x for x, _ in on], [y for _, y in on]; x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys); w, h = x1 - x0 + 1, y1 - y0 + 1; rb = (w + 7) // 8
    data = bytearray(rb * h)
    if not blank:
        for x, y in on: data[(y1 - y) * rb + ((x - x0) >> 3)] |= 0x80 >> ((x - x0) & 7)
    g = ebdt_bitmap_format_1(b"", None); m = SmallGlyphMetrics(); m.height, m.width, m.BearingX, m.BearingY, m.Advance = h, w, x0, y1 + 1, adv; g.metrics, g.imageData = m, bytes(data)
    return g


n, o, s = Cutter(nerd), Cutter(entropy), [Cutter(p) for p in symb]
extra = {}                                  # size -> {code: (pixels, advance)}, the same in every style


def prepare(letters, descs):
    for size in [BASE] + ICON_SIZES:
        have, desc = letters, descs[size]
        got = {c: (on, size // 2) for c, on in symbols(have, n, s, size, desc).items()}
        for c, on in cut_icons(n, o, size, desc).items(): got[c] = (on, size // 2 if 0xE0A0 <= c <= 0xE0D7 else size)
        if size == BASE:
            for c, on in read_icons(icons_file, size - desc).items(): got[c] = (on, size)
        extra[size] = got


def build(style, letter, weight):
    src = {z: TTFont(ter / f"ter-u{z}{letter}.otb") for z in SIZES}
    cmaps = {z: f.getBestCmap() for z, f in src.items()}; strikes = {z: f["EBDT"].strikeData[0] for z, f in src.items()}
    descs = {z: -f["EBLC"].strikes[0].bitmapSizeTable.hori.descender for z, f in src.items()}
    letters = sorted(cmaps[BASE])
    more = sorted(extra[BASE]); asc = BASE - descs[BASE]
    name = {c: f"u{c:04X}" for c in letters + more}
    order = [".notdef"] + [name[c] for c in sorted(name)]
    ink = {name[c]: (unpack(strikes[BASE][cmaps[BASE][c]]), W) for c in letters} | {name[c]: extra[BASE][c] for c in more}
    ink[".notdef"] = ink.get("uFFFD", (set(), W))
    glyphs, metrics = {}, {}
    for g in order:
        on, adv = ink[g]; pen = TTGlyphPen(None)
        for p in outlines(on):
            pen.moveTo((p[0][0] * U, p[0][1] * U)); [pen.lineTo((x * U, y * U)) for x, y in p[1:]]; pen.closePath()
        glyphs[g] = pen.glyph(); metrics[g] = (adv * U, min((x for x, _ in on), default=0) * U)
    fb = FontBuilder(BASE * U, isTTF=True); fb.setupGlyphOrder(order); fb.setupCharacterMap(name | {0x202F: name[0xA0]}); fb.setupGlyf(glyphs)   # U+202F: the space in "9:00 p. m."
    fb.setupHorizontalMetrics(metrics); fb.setupHorizontalHeader(ascent=asc * U, descent=(asc - BASE) * U)
    legacy = {"familyName": FAMILY, "styleName": style} if style in ("Regular", "Bold") else \
        {"familyName": f"{FAMILY} {style}", "styleName": "Regular", "typographicFamily": FAMILY, "typographicSubfamily": style}
    ps = f"EntropyMono-{style}"
    fb.setupNameTable(legacy | {"uniqueFontIdentifier": f"{ps}-1.0", "fullName": f"{FAMILY} {style}".removesuffix(" Regular"), "psName": ps, "version": "Version 1.0",
        "copyright": "Copyright (C) 2020 Dimitar Toshkov Zhekov (Terminus Font); outlines, symbols and icons for Entropy", "licenseDescription": "SIL Open Font License, Version 1.1",
        "licenseInfoURL": "https://openfontlicense.org"})
    fb.setupOS2(version=4, usWeightClass=weight, sTypoAscender=asc * U, sTypoDescender=(asc - BASE) * U, sTypoLineGap=0, usWinAscent=asc * U, usWinDescent=(BASE - asc) * U, sxHeight=9 * U, sCapHeight=13 * U,
                achVendID="ENTR", fsSelection=0x20 | 0x80 if style == "Bold" else 0x40 | 0x80, xAvgCharWidth=W * U)
    fb.font["OS/2"].panose.bFamilyType, fb.font["OS/2"].panose.bProportion = 2, 9
    # GTK draws an underline where these say, without rounding: at 16 px that is one whole pixel, two under the letters.
    fb.setupPost(isFixedPitch=1, keepGlyphNames=False, underlinePosition=-U * 3 // 2, underlineThickness=U * 5 // 4); fb.font["head"].macStyle = 1 if style == "Bold" else 0

    dt, lc = newTable("EBDT"), newTable("EBLC"); dt.version = lc.version = 2.0; dt.strikeData, lc.strikes = [], []
    for z in SIZES:
        # Cut to their ink: a program that asks how tall a figure is must not get the height of its cell.
        data = {name[c]: pack(unpack(g), g.metrics.Advance) for c in letters if (g := strikes[z].get(cmaps[z].get(c)))}
        for c, (on, adv) in extra.get(z, {}).items():
            if c in name and name[c] not in data: data[name[c]] = pack(on, adv)
        st = eblc.Strike(); st.bitmapSizeTable = copy.deepcopy(src[z]["EBLC"].strikes[0].bitmapSizeTable); st.indexSubTables = []
        run = []; runs = []
        for g in order:                     # one table for each unbroken run of glyphs
            if g in data: run.append(g)
            elif run: runs.append(run); run = []
        if run: runs.append(run)
        for names in runs:
            t = eblc.eblc_sub_table_classes[1](None, None); t.names, t.indexFormat, t.imageFormat = names, 1, 1; st.indexSubTables.append(t)
        dt.strikeData.append(data); lc.strikes.append(st)
    fb.font["EBDT"], fb.font["EBLC"] = dt, lc
    path = out / f"EntropyMono-{style}.ttf"; fb.save(path)
    print(f"{path.name}: {len(letters)} letters, {len(more)} symbols and icons, {path.stat().st_size // 1024} KB")


out.mkdir(parents=True, exist_ok=True)
first = {z: TTFont(ter / f"ter-u{z}b.otb")["EBLC"].strikes[0].bitmapSizeTable.hori.descender for z in SIZES}
prepare(set(TTFont(ter / f"ter-u{BASE}b.otb").getBestCmap()), {z: -d for z, d in first.items()})
work = {}                                   # the three styles at once; what they share is ready
for job in (("Regular", "b", 400), ("Bold", "b", 700), ("Light", "n", 300)):
    if (pid := os.fork()) == 0:
        try: build(*job)
        except BaseException as e: print(f"{job[0]}: {e!r}", file=sys.stderr); os._exit(1)
        sys.stdout.flush(); os._exit(0)
    work[pid] = job[0]
if any(os.waitpid(p, 0)[1] for p in work): sys.exit("the font was not made")
