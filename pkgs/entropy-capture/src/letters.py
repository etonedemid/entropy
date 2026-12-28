#!/usr/bin/env python3
# Author: etonedemid
"""Writes letters.hpp: the pixels of Entropy Mono at 20 px, which is the only size there is. Run again when the font changes:
letters.py FONT.ttf >letters.hpp"""
import sys
from PIL import Image, ImageDraw, ImageFont

font = ImageFont.truetype(sys.argv[1], 20)
print("""// Author: etonedemid
// Made by letters.py from Entropy Mono: from space to ~, twenty rows of ten pixels each, three hex digits a row.
#pragma once
#include <array>
#include <string_view>

namespace capture {

inline constexpr int letter_width = 10, letter_height = 20;
inline constexpr std::array<std::string_view, 95> letter_rows = {""")
for code in range(32, 127):
    cell = Image.new("L", (10, 20)); draw = ImageDraw.Draw(cell); draw.fontmode = "1"; draw.text((0, 0), chr(code), font=font, fill=255)
    print('    "' + "".join(f"{sum((cell.getpixel((x, y)) > 0) << (9 - x) for x in range(10)):03x}" for y in range(20)) + '",')
print("};\n\n}")
