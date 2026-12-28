"""Is the font what the rest of the system counts on?   check.py FONT.ttf..."""
import sys
from fontTools.ttLib import TTFont

WORDS = "The quick brown fox 0123456789 [####----] $ > ~ / \\ ok \u0411\u044b\u0441\u0442\u0440\u043e \u00f1\u00e9\u00fc \u2500\u2502\u250c\u2588\u2591\u2593"
ICONS = [0xE900, 0xF011, 0xF0A0, 0xE0B0]
for path in sys.argv[1:]:
    f = TTFont(path); names = f.getBestCmap(); em = f["head"].unitsPerEm; u = em // 20; h = f["hhea"]
    assert em == 1280 and h.ascent - h.descent == em and h.lineGap == 0, f"{path}: a line is not 20 pixels"
    for c in WORDS: assert ord(c) in names, f"{path}: no {c!r}"
    for c in WORDS: assert f["hmtx"][names[ord(c)]][0] == 10 * u, f"{path}: {c!r} is not one cell wide"
    for c in ICONS: assert c in names, f"{path}: no U+{c:04X}"
    glyf = f["glyf"]
    for n in names.values():
        g = glyf[n]
        assert g.numberOfContours <= 0 or all(x % u == 0 and y % u == 0 for x, y in g.coordinates), f"{path}: {n} is off the grid"
    for data, strike in zip(f["EBDT"].strikeData, f["EBLC"].strikes):
        size = strike.bitmapSizeTable.ppemY; g = data[names[ord("0")]].metrics
        assert g.height < size * 0.75, f"{path}: a figure at {size} px says it is {g.height} px tall"
    print(f"{path.rsplit('/', 1)[-1]}: {len(names)} characters, all on the grid")
