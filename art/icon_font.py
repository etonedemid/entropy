#!/usr/bin/env python3
"""Puts our mark in Entropy's icon font in place of its own (U+E900), for the menu button and every other place that
draws the logo as a letter:  python3 icon_font.py ORIGINALS   writes art/entropy.ttf, which logo.py ships.
Needs fontTools, which the tools' folder does not have; run it on any computer that does, after the font changes."""
import pathlib, sys
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from galaxy import SMALL
from logo import cells, outline

font = TTFont(pathlib.Path(sys.argv[1]) / "usr/share/fonts/entropy/entropy.ttf", recalcTimestamp=False)
name = font.getBestCmap()[0xE900]; glyphs = font["glyf"]; old = glyphs[name]
size = max(old.xMax - old.xMin, old.yMax - old.yMin) // 20 * 20      # whole units to a square
unit = size // 20; left = (old.xMin + old.xMax - size) // 2; top = (old.yMin + old.yMax + size) // 2
pen = TTGlyphPen(None)
for loop in outline(cells(SMALL)):
    pen.moveTo((left + loop[0][0] * unit, top - loop[0][1] * unit))
    for x, y in loop[1:]: pen.lineTo((left + x * unit, top - y * unit))
    pen.closePath()
glyphs[name] = pen.glyph(); glyphs[name].recalcBounds(glyphs)
advance = font["hmtx"][name][0]; font["hmtx"][name] = (advance, glyphs[name].xMin)
out = pathlib.Path(__file__).with_name("entropy.ttf"); font.save(out)
print(f"{out}: {name}, {unit} units to a square, was {old.xMin},{old.yMin},{old.xMax},{old.yMax} advance {advance} em {font['head'].unitsPerEm}")
