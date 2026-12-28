# Author: etonedemid
"""Entropy Mono for web pages: the same letters on whole pixels, without the help of the system's font settings.

    webfont.py EntropyMono-Regular.ttf OUT_FOLDER

A page inside Steam's own container cannot see /etc/fonts, so it would smooth the letters and scale one drawing to every
size. These two fonts carry the drawings as outlines that end on whole pixels:

  client.woff   the 16 px drawing. Sharp at 16, 32, 48 and 64 px, which are the only sizes our sheet for the client uses.
  web.woff      the drawings for 12 to 24 px in one font with an "optical size" axis. The browser sets that axis to the
                size of the text by itself, and the font answers with the drawing made for that size (or the next smaller
                one, scaled so that its pixels are whole pixels again). So text of any whole size is sharp, in pages whose
                sizes we do not choose.

The letters are Terminus Font's (SIL OFL 1.1, see entropy-type's LICENSES.txt), read from the font entropy-type builds.
"""
import pathlib, sys
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont, newTable
from fontTools.ttLib.tables._f_v_a_r import Axis
from fontTools.varLib.featureVars import addFeatureVariations

src, out = TTFont(sys.argv[1]), pathlib.Path(sys.argv[2])
cmap = src.getBestCmap()
strike = {s.bitmapSizeTable.ppemX: d for s, d in zip(src["EBLC"].strikes, src["EBDT"].strikeData)}
EM = 10080                                     # divisible by 12, 14, 16, 18, 20, 24, 28 and 32

RANGES = [(0x20, 0x17F), (0x192, 0x192), (0x218, 0x21B), (0x2C6, 0x2DD), (0x370, 0x3FF), (0x400, 0x4FF), (0x2010, 0x203E),
          (0x2070, 0x208E), (0x20A0, 0x20BF), (0x2100, 0x2126), (0x2150, 0x215E), (0x2190, 0x21FF), (0x2200, 0x22FF),
          (0x2300, 0x23FF), (0x2500, 0x25FF), (0x2600, 0x26FF), (0x2700, 0x27BF), (0x2B00, 0x2BFF), (0xFFFD, 0xFFFD)]
CORE = [(0x20, 0x7E), (0xA0, 0x17F), (0x400, 0x45F), (0x490, 0x491), (0x2010, 0x2026), (0x2030, 0x203A), (0x20A0, 0x20BF), (0x2122, 0x2122)]
wanted = lambda ranges: [c for a, b in ranges for c in range(a, b + 1) if c in cmap]


def unpack(g):
    """Set pixels of a bitmap glyph, x from its origin and y up from the base line."""
    m = g.metrics; rb = (m.width + 7) // 8
    return {(m.BearingX + c, m.BearingY - 1 - r) for r in range(m.height) for c in range(m.width) if g.imageData[r * rb + (c >> 3)] >> (7 - (c & 7)) & 1}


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


def letter(c, size):
    """The drawing for `size` pixels as an outline, its advance and its left edge, all in font units."""
    g = strike[size].get(cmap[c])
    if g is None: return None
    on, u = unpack(g), EM / size; pen = TTGlyphPen(None)
    for p in outlines(on):
        pen.moveTo((round(p[0][0] * u), round(p[0][1] * u))); [pen.lineTo((round(x * u), round(y * u))) for x, y in p[1:]]; pen.closePath()
    return pen.glyph(), round(g.metrics.Advance * u), round(min((x for x, _ in on), default=0) * u)


def make(name, base, others, scaled, ascent):
    """base: the drawing used where nothing else is said. others: {font size: drawing}. scaled: {font size: (drawing, factor)}."""
    glyphs, metrics, order, chars = {}, {}, [".notdef"], {}
    glyphs[".notdef"], metrics[".notdef"] = TTGlyphPen(None).glyph(), (EM // 2, 0)
    drawings = [base] + sorted(({d for d in others.values()} | {d for d, _ in scaled.values()}) - {base})
    for d in drawings:
        for c in wanted(RANGES):
            if d != base and c not in chars: continue
            if (got := letter(c, d)) is None: continue
            n = f"{c:X}.{d}"; glyphs[n], metrics[n] = got[0], got[1:]; order.append(n)
            if d == base: chars[c] = n
    rules = []
    for size, d in others.items():
        if d != base: rules.append((size, {chars[c]: f"{c:X}.{d}" for c in chars if f"{c:X}.{d}" in glyphs}))
    for size, (d, k) in scaled.items():
        swap = {}
        for c in wanted(CORE):
            of = f"{c:X}.{d}"
            if of not in glyphs or c not in chars: continue
            n = f"{of}.{size}"; pen = TTGlyphPen(glyphs); pen.addComponent(of, (k, 0, 0, k, 0, 0))
            glyphs[n] = pen.glyph(); metrics[n] = (round(metrics[of][0] * k), round(metrics[of][1] * k)); order.append(n); swap[chars[c]] = n
        rules.append((size, swap))
    fb = FontBuilder(EM, isTTF=True); fb.setupGlyphOrder(order); fb.setupCharacterMap(chars); fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics(metrics); fb.setupHorizontalHeader(ascent=round(EM * ascent), descent=-round(EM * (1 - ascent)))
    fb.setupNameTable({"familyName": "Entropy Mono Web", "styleName": "Regular", "psName": f"EntropyMonoWeb-{name}", "version": "Version 1.0",
                       "copyright": "Copyright (C) 2020 Dimitar Toshkov Zhekov (Terminus Font); outlines for Entropy",
                       "licenseDescription": "SIL Open Font License, Version 1.1", "licenseInfoURL": "https://openfontlicense.org"})
    fb.setupOS2(sTypoAscender=round(EM * ascent), sTypoDescender=-round(EM * (1 - ascent)), sTypoLineGap=0, usWinAscent=round(EM * ascent),
                usWinDescent=round(EM * (1 - ascent)), sxHeight=EM * 9 // 20, sCapHeight=EM * 13 // 20, xAvgCharWidth=EM // 2)
    fb.setupPost(isFixedPitch=1, keepGlyphNames=False); f = fb.font
    if rules:
        axis = Axis(); axis.axisTag, axis.minValue, axis.defaultValue, axis.maxValue, axis.flags = "opsz", 6, base, 144, 0
        axis.axisNameID = f["name"].addName("Optical size"); f["fvar"] = newTable("fvar"); f["fvar"].axes, f["fvar"].instances = [axis], []
        f["gvar"] = newTable("gvar"); f["gvar"].version, f["gvar"].reserved, f["gvar"].variations = 1, 0, {g: [] for g in order}
        norm = lambda v: (v - base) / (base - axis.minValue) if v < base else (v - base) / (axis.maxValue - base)
        lo = {s: (6 if s == min(z for z, _ in rules) else s - .5) for s, _ in rules}
        addFeatureVariations(f, [([{"opsz": (norm(max(6, lo[s])), norm(s + .49))}], swap) for s, swap in sorted(rules)], "rvrn")
    f.flavor = "woff"; out.mkdir(parents=True, exist_ok=True); p = out / f"{name}.woff"; f.save(p)
    print(f"{p.name}: {len(chars)} letters, {len(order)} glyphs, {p.stat().st_size // 1024} KB")


make("client", 16, {}, {}, .75)
exact = {12: 12, 14: 14, 18: 18, 20: 20, 24: 24, 28: 14, 36: 18, 40: 20, 48: 24}
near = {s: (d, d * m / s) for s, d, m in [(9, 12, 1), (10, 12, 1), (11, 12, 1), (13, 12, 1), (15, 14, 1), (17, 16, 1), (19, 18, 1), (21, 20, 1),
        (22, 20, 1), (23, 20, 1), (25, 24, 1), (26, 24, 1), (27, 24, 1), (29, 14, 2), (30, 14, 2), (31, 14, 2), (33, 16, 2), (34, 16, 2), (35, 16, 2)]}
make("web", 16, exact, near, .8)
