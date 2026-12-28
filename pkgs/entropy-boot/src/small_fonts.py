"""small_fonts.py FOLDER small.bin: the printable ASCII of Terminus bold in the sizes a letter shrinks through on its way
into the whirl, largest first. Per size 95 letters, per letter HEIGHT rows of 2 bytes, the leftmost dot in the top bit."""
import struct, sys
from fontTools.ttLib import TTFont
SIZES = (28, 24, 22, 20, 18, 16, 14, 12); out = b""
for h in SIZES:
    f = TTFont(f"{sys.argv[1]}/ter-u{h}b.otb"); strike = f["EBDT"].strikeData[0]; asc = round(f["hhea"].ascent * h / (f["hhea"].ascent - f["hhea"].descent)); cmap = f.getBestCmap()
    for cp in range(32, 127):
        g = strike[cmap[cp]]; m = g.metrics; rb = (m.width + 7) // 8; rows = [0] * h
        for r in range(m.height):
            y = asc - m.BearingY + r
            if 0 <= y < h: rows[y] = (int.from_bytes(g.imageData[r * rb:(r + 1) * rb].ljust(3, b"\0")[:3], "big") >> 8 + m.BearingX) & 0xffff
        out += b"".join(struct.pack(">H", v) for v in rows)
open(sys.argv[2], "wb").write(out); print(len(out), "bytes")
