#!/usr/bin/env python3
"""Draws the EntropyOS mark and wordmark and writes every file that shows them.

  python3 logo.py ORIGINALS OUT      ORIGINALS: a root folder with the desktop's first files (build/stable),
                                     OUT: the package's files (pkgs/entropy-look/files)

The mark is a small spiral galaxy, drawn in galaxy.py. The wordmark's letters let go of their squares toward the right.
The wordmark is WORD, 81x19, the grid of the wordmark it replaces. `art/build` runs this in the tools' folder.
"""
import pathlib, re, sys
from PIL import Image, ImageDraw
import galaxy

RED = "#e01414"

# E N T R O P hold; Y O S let go. # is a square in its letter, o one that has come loose.
WORD = """
..............................................................................o..
....................................................................o.....o......
......................................................................o..........
######..##...##..######..#######...#####...#######..##....##...#####...#####.#o..
######..###..##..######..#######..#######..#######..##....##..#######..####.##..o
##......###..##....##....##...##..##...##..##...##..##....##..##...##..##....o...
##......####.##....##....##...##..##...##..##...##..###..###..##...##..##........
##......####.##....##....##...##..##...##..##...##...######...##...##..##......o.
#####...##.#.##....##....#######..##...##..#######....####....##....#.o###.##....
#####...##.####....##....#######..##...##..#######.....##.....##...##..####.##..o
##......##.####....##....##.##....##...##..##..........##.....##...##......#.#...
##......##..###....##....##.##....##...##..##..........##.....##...#........##.o.
##......##..###....##....##..##...##...##..##..........##.....##...##........#...
##......##...##....##....##..##...##...##..##..........#......##...##.o.....#...o
######..##...##....##....##...##..#######..##..........##.....####.##..##.##.#...
######..##...##....##....##...##...#####...##...........#......####....#.####..o.
..............................................................o............o.....
..........................................................o.......o.....o......o.
.................................................................................
""".split()


def cells(rows, kinds="#"):
    return {(x, y) for y, row in enumerate(rows) for x, c in enumerate(row) if c in kinds}

def outline(on):
    """The outline of a set of unit squares as an SVG path, clockwise, holes the other way round, no seams inside."""
    edges = {}
    for x, y in on:
        for a, b, beside in (((x, y), (x + 1, y), (x, y - 1)), ((x + 1, y), (x + 1, y + 1), (x + 1, y)),
                             ((x + 1, y + 1), (x, y + 1), (x, y + 1)), ((x, y + 1), (x, y), (x - 1, y))):
            if beside not in on: edges.setdefault(a, []).append(b)
    loops = []
    while edges:
        start = min(edges, key=lambda p: (p[1], p[0])); loop = [start]; at, way = start, None
        while True:
            ends = edges[at]
            # Where two squares touch at a corner, turn right, so each keeps its own outline.
            right = (-way[1], way[0]) if way else None
            to = next((e for e in ends if right and (e[0] - at[0], e[1] - at[1]) == right), ends[0])
            ends.remove(to)
            if not ends: del edges[at]
            step = (to[0] - at[0], to[1] - at[1])
            if step == way: loop[-1] = to
            else: loop.append(to)
            at, way = to, step
            if at == start: break
        loops.append(loop[:-1] if loop[-1] == loop[0] else loop)
    return loops

def path(on):
    d = ""
    for loop in outline(on):
        d += "M%d %d" % loop[0]; px, py = loop[0]
        for x, y in loop[1:]: d += f"H{x}" if y == py else f"V{y}"; px, py = x, y
        d += "Z"
    return d

def svg(w, h, body): return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}">{body}</svg>\n'

def mark_svg(n, pad=0):
    """The galaxy as squares, one path to a color."""
    g = galaxy.small(n) if n <= 32 else galaxy.levels(n); by = {}
    for y, row in enumerate(g):
        for x, l in enumerate(row):
            if l: by.setdefault(l, set()).add((x + pad, y + pad))
    return svg(n + 2 * pad, n + 2 * pad, "".join(f'<path fill="{galaxy.RAMP[l]}" d="{path(on)}"/>' for l, on in sorted(by.items())))

def blocks(on, w, h):
    """Rows of half blocks, two squares to a character."""
    return ["".join(" ▀▄█"[((x, y) in on) + 2 * ((x, y + 1) in on)] for x in range(w)).rstrip() for y in range(0, h, 2)]

def ansi(n=36):
    """The galaxy for a terminal, two squares to a character, in true color."""
    color = {(x, y): galaxy.rgb(galaxy.RAMP[l]) for y, row in enumerate(galaxy.levels(n)) for x, l in enumerate(row) if l}
    color |= {p: galaxy.rgb(galaxy.RAMP[l]) for p, l in galaxy.stars(n).items()}
    out = []
    for y in range(0, n, 2):
        line, last = "", None
        for x in range(n):
            top, low = color.get((x, y)), color.get((x, y + 1))
            if not top and not low: want, ch = None, " "
            elif top == low: want, ch = (top, None), "█"
            elif top and low: want, ch = (top, low), "▀"
            else: want, ch = (top or low, None), "▀" if top else "▄"
            if want != last and (want or (last and last[1])):
                line += "\x1b[0m" if not want else ("\x1b[0m" if last and last[1] else "") + "\x1b[38;2;%d;%d;%dm" % want[0] \
                        + ("\x1b[48;2;%d;%d;%dm" % want[1] if want[1] else "")
                last = want
            line += ch
        out.append(line.rstrip() + "\x1b[0m")
    return "\n".join(out) + "\n"

LOGO_QML = '''import QtQuick
import QtQuick.Shapes

// The EntropyOS wordmark, drawn by art/logo.py on the 81x19 grid of the one it replaces: 810x190, a 10px square each.
// The letters take `color`; the squares that have come loose are darker. The start-up cover, the login screen and the
// boot splash draw it at any width with height = width * 19 / 81.
Item {
  id: logo

  property color color

  width: 810
  height: 190

  readonly property string wordmarkPath: "%s"
  readonly property string loosePath: "%s"

  Repeater {
    model: [
      { path: logo.wordmarkPath, color: logo.color },
      { path: logo.loosePath, color: Qt.tint(logo.color, "#73000000") }
    ]

    Shape {
      required property var modelData

      width: logo.width
      height: logo.height

      ShapePath {
        fillColor: modelData.color
        strokeColor: "transparent"
        fillRule: ShapePath.OddEvenFill
        scale: Qt.size(logo.width / 81, logo.height / 19)

        PathSvg {
          path: modelData.path
        }
      }
    }
  }
}
'''

def sized(size):
    """The mark centered in size x size, at the largest whole number of pixels to a square."""
    k = size // 64; m = galaxy.picture(64, k); im = Image.new("RGBA", (size, size)); im.paste(m, ((size - 64 * k) // 2,) * 2, m); return im

def main(orig, out):
    orig, out = pathlib.Path(orig), pathlib.Path(out)
    lay = {}                                        # overlay: path -> contents
    def put(p, data):
        p = out / p; p.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(data, Image.Image): data.save(p, optimize=True)
        else: p.write_text(data)
    def over(p, data): lay[p] = data; put("usr/share/entropy/overlay/" + p, data)

    held, loose = cells(WORD), cells(WORD, "o"); word = held | loose
    lit = lambda n, least=3: {(x, y) for y, row in enumerate(galaxy.levels(n)) for x, l in enumerate(row) if l >= least}
    share = "usr/share/entropy/logo/"
    put(share + "mark.svg", mark_svg(64))
    put(share + "mark-mono.svg", svg(20, 20, f'<path fill="currentColor" d="{path(cells(galaxy.SMALL))}"/>'))
    put(share + "wordmark.svg", svg(81, 19, f'<path fill="{RED}" d="{path(held)}"/><path fill="#7a0b0b" d="{path(loose)}"/>'))
    put(share + "wordmark-mono.svg", svg(81, 19, f'<path fill="currentColor" d="{path(word)}"/>'))
    put(share + "logo.ansi", ansi())
    put(share + "logo.txt", "\n".join(blocks(lit(36), 36, 36)) + "\n")
    put(share + "wordmark.txt", "\n".join(blocks(word, 81, 20)) + "\n")
    put(share + "mark-512.png", galaxy.picture(64, 8, True))
    # For the start button: the level of every square (times 40), sixteen steps of a half turn; the shell gives the colors.
    put(share + "galaxy-28x16.png", galaxy.frames(28, 16))

    icons = "usr/share/icons/hicolor/"
    put(icons + "scalable/apps/entropyos.svg", mark_svg(48))
    put(icons + "symbolic/apps/entropyos-symbolic.svg", svg(20, 20, f'<path fill="#bebebe" d="{path(cells(galaxy.SMALL))}"/>'))
    for size, n in ((16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 64), (256, 64), (512, 64)):
        put(f"{icons}{size}x{size}/apps/entropyos.png", galaxy.picture(n, size // n))

    # The older copies, wherever the old marks still show.
    over("usr/share/entropy/desktop/default/splash/ui/Logo.qml", LOGO_QML % (path(held), path(loose)))
    over("usr/share/entropy/desktop/logo.txt", "\n".join(blocks(word, 81, 20)) + "\n")
    over("usr/share/entropy/desktop/logo.svg", svg(81, 19, f'<path d="{path(word)}"/>').replace("<svg ", '<svg width="1215" height="285" '))
    big = "\n".join("".join("██" if (x, y) in lit(28) else "  " for x in range(28)).rstrip() for y in range(28)) + "\n"
    over("usr/share/entropy/desktop/icon.txt", big)
    over("etc/skel/.config/entropy/branding/about.txt", big)
    over("etc/skel/.config/entropy/branding/screensaver.txt", lay["usr/share/entropy/desktop/logo.txt"])
    over("usr/share/entropy/desktop/icon.png", sized(300))
    over("usr/share/pixmaps/entropy.png", sized(300))
    im = Image.new("RGBA", (800, 188)); d = ImageDraw.Draw(im)      # Plymouth's, 9 px to a square
    for x, y in word: d.rectangle([35 + x * 9, 8 + y * 9, 43 + x * 9, 16 + y * 9], fill=RED if (x, y) in held else "#7a0b0b")
    over("usr/share/plymouth/themes/entropy/logo.png", im)
    im = Image.new("RGB", (3840, 2160)); m = galaxy.picture(64, 6); im.paste(m, (1728, 888), m)
    over("usr/share/plymouth/themes/entropy/shutdown.png", im)

    # The shutdown icon is drawn on the machine in the theme's accent, from a 15x15 mask with five bands of shading.
    src = (orig / "usr/bin/entropy-theme-set-splash-icon").read_text()
    mask = "MASK = (\n" + "".join(f'    "{r}",\n' for r in galaxy.tiny(15)) + ")"
    new = re.sub(r"MASK = \(\n.*?\n\)", mask, src, count=1, flags=re.S)
    new = re.sub(r"BAND_FOR_ROW = \(.*?\)", "BAND_FOR_ROW = (2,) * 15", new, count=1)
    if new.count("BAND_FOR_ROW = (2,)") != 1 or galaxy.tiny(15)[7] not in new: sys.exit("entropy-theme-set-splash-icon changed; look at it again")
    over("usr/bin/entropy-theme-set-splash-icon", new)

    font = pathlib.Path(__file__).with_name("entropy.ttf")          # made by icon_font.py
    if font.exists():
        for p in ("usr/share/fonts/entropy/entropy.ttf", "usr/share/entropy/desktop/default/fonts/entropy/entropy.ttf"):
            lay[p] = None; q = out / "usr/share/entropy/overlay" / p
            q.parent.mkdir(parents=True, exist_ok=True); q.write_bytes(font.read_bytes())
    for p in lay: (out / "usr/share/entropy/overlay" / p).chmod((orig / p).stat().st_mode & 0o777)     # the splash icon is a program

    print(f"logo: galaxy, {len(held)} squares of the wordmark held, {len(loose)} loose; now run lib/overlay-sums entropy-look")

if __name__ == "__main__":
    if len(sys.argv) != 3: sys.exit(__doc__)
    if {len(r) for r in WORD} != {81} or len(WORD) != 19: sys.exit(f"the wordmark is off its grid: {[len(r) for r in WORD]}")
    main(*sys.argv[1:])
