"""Entropy Console: the start-up console's bitmap letters as an outline font, so the desktop can draw the
same log the kernel drew, pixel for pixel, and use the letters large. Latin, Cyrillic, boxes and blocks.

Made from Terminus Bold 16x32 (Dimitar Toshkov Zhekov, SIL Open Font License 1.1). That license reserves the
original name for the original, hence the new one.   console_font.py ter-u32b.otb OUT.ttf
"""
import sys
from fontTools.ttLib import TTFont
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

src, out = sys.argv[1:3]
f = TTFont(src); cmap = f.getBestCmap(); strike = f["EBDT"].strikeData[0]
U = 32                                     # font units per bitmap pixel: 32 px tall = 1024 units
ASC = f["hhea"].ascent

def pixels(g):
    m = g.metrics; w, h, bx, by = m.width, m.height, m.BearingX, m.BearingY
    rb = (w + 7) // 8; on = set()
    for r in range(h):
        row = g.imageData[r * rb:(r + 1) * rb]
        for c in range(w):
            if row[c >> 3] >> (7 - (c & 7)) & 1: on.add((bx + c, by - 1 - r))
    return on, m.Advance

def outlines(on):
    """Closed paths around the set pixels, clockwise outside and counterclockwise in holes, corners only."""
    edge = {}
    for x, y in on:
        for a, b, n in (((x, y), (x, y + 1), (x - 1, y)), ((x, y + 1), (x + 1, y + 1), (x, y + 1)),
                        ((x + 1, y + 1), (x + 1, y), (x + 1, y)), ((x + 1, y), (x, y), (x, y - 1))):
            if n not in on: edge.setdefault(a, []).append(b)
    paths = []
    while edge:
        start = next(iter(edge)); at = start; d = None; path = []
        while True:
            nexts = edge[at]
            # Where two pixels touch only at a corner, turn right, which keeps them separate shapes.
            to = nexts[0] if len(nexts) == 1 or d is None else min(nexts, key=lambda p: (d[0] * (p[1] - at[1]) - d[1] * (p[0] - at[0])))
            nexts.remove(to)
            if not nexts: del edge[at]
            nd = (to[0] - at[0], to[1] - at[1])
            if nd != d: path.append(at)
            d, at = nd, to
            if at == start: break
        if len(path) > 2 and (path[0][0] == path[1][0] == path[-1][0] or path[0][1] == path[1][1] == path[-1][1]): path.pop(0)
        paths.append(path)
    return paths

glyphs, metrics = {}, {}
order = [".notdef"] + [n for n in dict.fromkeys(cmap.values()) if n != ".notdef"]
for n in order:
    pen = TTGlyphPen(None); adv = 16
    if n in strike:
        on, adv = pixels(strike[n])
        for p in outlines(on):
            pen.moveTo((p[0][0] * U, p[0][1] * U)); [pen.lineTo((x * U, y * U)) for x, y in p[1:]]; pen.closePath()
    glyphs[n] = pen.glyph(); metrics[n] = (adv * U, 0)
fb = FontBuilder(1024, isTTF=True); fb.setupGlyphOrder(order); fb.setupCharacterMap(cmap); fb.setupGlyf(glyphs)
metrics = {n: (a, fb.font["glyf"][n].xMin if fb.font["glyf"][n].numberOfContours else 0) for n, (a, _) in metrics.items()}
fb.setupHorizontalMetrics(metrics); fb.setupHorizontalHeader(ascent=ASC, descent=ASC - 1024)
name = "Entropy Console"
fb.setupNameTable({"familyName": name, "styleName": "Regular", "uniqueFontIdentifier": "EntropyConsole-1.0", "fullName": name, "psName": "EntropyConsole", "version": "Version 1.0",
    "copyright": "Copyright (C) 2020 Dimitar Toshkov Zhekov (Terminus Font); outlines for Entropy", "licenseDescription": "SIL Open Font License, Version 1.1"})
fb.setupOS2(sTypoAscender=ASC, sTypoDescender=ASC - 1024, sTypoLineGap=0, usWinAscent=ASC, usWinDescent=1024 - ASC, sxHeight=14 * U, sCapHeight=20 * U, achVendID="ENTR")
fb.setupPost(isFixedPitch=1); fb.save(out); print(out, len(order), "glyphs")
