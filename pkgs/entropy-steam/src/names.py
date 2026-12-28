# Author: etonedemid
"""Makes files/usr/lib/entropy/steam/names.json: names.py STEAM_FOLDER

src/names lists our names for parts of Steam with the scrambled class each had when we looked ("PlayButton  Kv7QdVcb2UI-").
This adds what Steam's own sheets said about the class, so that `look` can find it again when an update scrambles it anew.
Run it by hand, with an unchanged Steam, when src/names has changed.
"""
import importlib.machinery, importlib.util, json, os, pathlib, re, sys
here = pathlib.Path(__file__).resolve().parent; to = here.parent / "files/usr/lib/entropy/steam"
loader = importlib.machinery.SourceFileLoader("look", str(to / "look")); look = importlib.util.module_from_spec(importlib.util.spec_from_loader("look", loader)); sys.dont_write_bytecode = True; loader.exec_module(look)
css = pathlib.Path(sys.argv[1]) / "steamui/css"
said, place = look.prints([p.read_text(encoding="utf-8", errors="replace") for p in sorted(css.glob("*.css"))])
names, out = {}, {}
for n, line in enumerate((here / "names").read_text().splitlines(), 1):
    if not (line := line.split("#")[0].strip()): continue
    name, scrambled = line.split()[:2]
    if name in names: sys.exit(f"names:{n}: {name} is there twice")
    if scrambled in names.values(): sys.exit(f"names:{n}: {scrambled} has two names")
    if scrambled not in said: print(f"names:{n}: {name} {scrambled} is in no sheet of this Steam"); continue
    names[name] = scrambled; out[name] = {"class": scrambled, "place": place[scrambled], "said": sorted(said[scrambled])}
used = set(re.findall(r"\.\$(\w+)", re.sub(r"/\*.*?\*/", "", (to / "client.css").read_text(), flags=re.S)))
for n in sorted(used - names.keys()): print(f"client.css uses {n}, which has no line in src/names")
(to / "names.json").write_text("{\n" + ",\n".join(f"{json.dumps(k)}:{json.dumps(v, separators=(',', ':'))}" for k, v in sorted(out.items())) + "\n}\n")
print(f"{len(out)} names, {len(names.keys() - used)} not used, {(to / 'names.json').stat().st_size // 1024} KB")
