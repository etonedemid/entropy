"""font_blob.py ter-u32b.otb font.bin: code point (4 bytes) and 32 rows of 2 bytes per letter, sorted."""
import struct, sys
from fontTools.ttLib import TTFont
f = TTFont(sys.argv[1]); asc = f["hhea"].ascent // 32; strike = f["EBDT"].strikeData[0]; out = b""
for cp, n in sorted(f.getBestCmap().items()):
    if n not in strike: continue
    g = strike[n]; m = g.metrics; rb = (m.width + 7) // 8; rows = [0] * 32
    for r in range(m.height):
        y = asc - m.BearingY + r
        if 0 <= y < 32: rows[y] = (int.from_bytes(g.imageData[r * rb:(r + 1) * rb].ljust(3, b"\0")[:3], "big") >> 8 + m.BearingX) & 0xffff
    out += struct.pack("<I", cp) + b"".join(struct.pack(">H", v) for v in rows)
open(sys.argv[2], "wb").write(out); print(len(out) // 68, "letters")
