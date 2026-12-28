#!/usr/bin/env python3
# Author: etonedemid
"""icons.py TTF OUT.css   reads src/icons and writes the rules that draw our font's icons in place of Steam's.
A drawing is a small one-bit picture used as a mask, so it takes the color of the words around it."""
import base64, pathlib, re, struct, sys, zlib
from fontTools.ttLib import TTFont

HERE = pathlib.Path(__file__).resolve().parent
ttf, out = sys.argv[1], sys.argv[2]; font = TTFont(ttf); names = font.getBestCmap()
STRIKES = {s.bitmapSizeTable.ppemY: (s.bitmapSizeTable.hori.ascender, d) for s, d in zip(font["EBLC"].strikes, font["EBDT"].strikeData)}


def picture(code, size):
    """The drawing in the middle of a square of that many pixels, as a data address."""
    rise, drawings = STRIKES[size]; g = drawings[names[code]]; m = g.metrics; rows = [bytearray((size + 7) // 8) for _ in range(size)]; top = rise - m.BearingY
    for y in range(m.height):
        row = g.getRow(y, bitDepth=1)
        for x in range(m.width):
            X, Y = x + m.BearingX, y + top
            if row[x >> 3] >> (7 - (x & 7)) & 1 and 0 <= X < size and 0 <= Y < size: rows[Y][X >> 3] |= 128 >> (X & 7)
    part = lambda kind, data: struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    png = b"\x89PNG\r\n\x1a\n" + part(b"IHDR", struct.pack(">IIBBBBB", size, size, 1, 3, 0, 0, 0)) + part(b"PLTE", b"\0\0\0\0\0\0") + part(b"tRNS", b"\0\xff") + part(b"IDAT", zlib.compress(b"".join(b"\0" + bytes(r) for r in rows), 9)) + part(b"IEND", b"")
    return "url(data:image/png;base64," + base64.b64encode(png).decode() + ")"


want = {}
for line in (HERE / "icons").read_text().splitlines():
    if not line.strip() or line.startswith("#"): continue
    code, key = re.match(r"(\S+)\s+('[^']*'|\S+)", line).groups()
    want.setdefault(code, []).append(f'path[d^="{key[1:-1]}"]' if key[0] == "'" else key)
sheet = ["@layer part {"]; drawn, gone = [], []
for code, keys in want.items():
    own = [k for k in keys if k.startswith(".")]; inner = [k for k in keys if not k.startswith(".")]
    who = ",".join([f"svg{k}" for k in own] + ([f"svg:has({','.join(inner)})"] if inner else []))
    if code == "0": gone.append(who); continue
    size = 32 if code.endswith("+") else 16; drawn.append(who)
    sheet.append(f"{who}{{--icon:{picture(int(code.rstrip('+'), 16), size)}{';--size:32px' if size > 16 else ''}}}")
sheet.append(f":is({','.join(drawn)}){{background:currentColor!important;mask:var(--icon) round(down,50%,1px) round(down,50%,1px)/var(--size,16px) var(--size,16px) no-repeat!important;min-width:var(--size,16px)!important;min-height:var(--size,16px)!important}}")
sheet.append(f":is({','.join(drawn)})>*{{display:none!important}}")
if gone: sheet.append(f"{','.join(gone)}{{display:none!important}}")
sheet.append("}"); pathlib.Path(out).write_text("\n".join(sheet) + "\n"); print(out, len(drawn), "icons,", sum(map(len, sheet)) // 1024, "KB")
