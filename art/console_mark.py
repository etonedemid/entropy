#!/usr/bin/env python3
"""The galaxy for the text console: half blocks in the console's own sixteen colors, as C strings for entropy-console.

    python3 art/console_mark.py pkgs/entropy-boot/src/mark.h
"""
import sys
import galaxy

N = 24                                      # squares a side: 24 letters wide, 12 lines high
COLOR = [0, 0, 4, 5, 2, 15, 9]              # a level's place in the console's palette (cmdline.d/10-log.conf)
fg = lambda c: ("1;" if c > 7 else "") + f"3{c % 8}"
bg = lambda c: ("5;" if c > 7 else "") + f"4{c % 8}"       # on this console the blink bit is a bright background

g = galaxy.small(N); lines = []
for y in range(0, N, 2):
    out, last = "", None
    for x in range(N):
        up, down = COLOR[g[y][x]], COLOR[g[y + 1][x]]
        if up == down: cell, look = (" ", "0") if up == 0 else ("\\u2588", "0;" + fg(up))
        elif up == 0: cell, look = "\\u2584", "0;" + fg(down)
        else: cell, look = "\\u2580", "0;" + fg(up) + (";" + bg(down) if down else "")
        if look != last: out += f"\\033[{look}m"; last = look
        out += cell
    lines.append(out.rstrip() + "\\033[0m")
open(sys.argv[1], "w").write("/* Made by art/console_mark.py. */\n#define MARK_W %d\n#define MARK_H %d\nstatic const char *const mark[MARK_H] = {\n%s\n};\n"
                             % (N, N // 2, ",\n".join(f'\t"{l}"' for l in lines)))
