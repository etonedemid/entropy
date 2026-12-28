#!/usr/bin/env python3
"""The app icon set "entropy" for Entropy's launcher: our drawings under the names desktop entries use.

    icons.py FILES     FILES is pkgs/entropy-shell/files; reads its usr/share/entropy/icons, writes usr/share/entropy/desktop/icons/entropy

Each drawing of icons/icons24.txt is written once as NAME.svg.tpl in the theme's text color and linked under its other names:
those of apps.json and icons/apps.txt. One unit is one square, so 24 px and its multiples are whole pixels.
"""
import fnmatch, json, pathlib, sys

here = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(here / "icons"))
from pixels import Sheet, path, table

files = pathlib.Path(sys.argv[1])
out = files / "usr/share/entropy/desktop/icons/entropy"
drawings = Sheet(24, here / "icons/icons24.txt", here / "icons/theme24.txt")

icons = {}                                                      # Icon= name -> drawing
for name, drawing in json.loads((files / "usr/share/entropy/icons/apps.json").read_text())["apps"].items():
    if not set(name) & set(" *?"): icons[name] = drawing
orig = next(p for p in (pathlib.Path("/orig"), here / "../build/base") if (p / "usr/share/entropy/desktop").is_dir())
lines = [(drawing, [drawing] + names) for _, drawing, names in table(here / "icons/names.txt")]
def generic(n): return next((d for d, names in lines if n in names), None) or next(d for d, names in lines if any(fnmatch.fnmatchcase(n, p) for p in names))
for _, drawing, names in table(here / "icons/apps.txt"):
    for n in names:
        if "*" not in n: icons[n] = generic(n) if drawing == "*" else drawing
        if (orig / f"usr/share/icons/breeze/apps/48/org.kde.{n}.svg").exists(): icons.setdefault(f"org.kde.{n}", icons[n])
for old in (orig / "usr/share/entropy/desktop/icons/papercraft").glob("entropy-agent-*.svg.tpl"):
    icons.setdefault(old.name[:-8], "robot")                    # agents without a mark of their own here
icons.pop("entropy", None)

if out.exists():
    for f in out.glob("*.tpl"): f.unlink()
out.mkdir(parents=True, exist_ok=True)
written = {}
for icon, name in sorted(icons.items(), key=lambda i: (i[1], i[0])):
    file = out / f"{icon}.svg.tpl"
    if name in written: file.symlink_to(written[name]); continue
    file.write_text(f'<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24"><path fill="{{{{ foreground }}}}" d="{path(drawings[name])}"/></svg>\n')
    written[name] = file.name
print(f"{len(written)} drawings under {len(icons)} names")
