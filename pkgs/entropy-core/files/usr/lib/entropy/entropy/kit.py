"""entropy kit: sets of tools for one kind of work, described in /usr/share/entropy/kits/NAME.toml."""
import glob
import os
import re

from . import ui
from .sysu import as_root, have, loud, person, read_json, write
from .sysu import run as call
from .ui import Stop, c, note, step, warn

USAGE = """entropy kit [list | show NAME | add NAME... | remove NAME...]
add or remove a set of tools for one kind of work.

  list             the kits, and which ones are here
  show NAME        what is in one
  add NAME...      install it
  remove NAME...   take away what adding it brought, except what something else needs

  -y, --yes        do not ask
      --no-aur     leave out what comes from the AUR
      --json       with list and show: print JSON for programs
  -h, --help       this text

your own kits go into /etc/entropy/kits, in the same form as those in /usr/share/entropy/kits.
"""
FOLDERS = os.environ.get("ENTROPY_KITS", "/usr/share/entropy/kits:/etc/entropy/kits").split(":")
STATE = "/var/lib/entropy/kits"         # NAME.json: what adding NAME brought that was not here before
LISTS = {"packages": [], "aur": [], "services": [], "groups": []}


def kits():
    import tomllib
    found = {}
    for path in (p for d in FOLDERS for p in sorted(glob.glob(f"{glob.escape(d)}/*.toml"))):
        name = os.path.basename(path)[:-5]
        try:
            with open(path, "rb") as f:
                k = tomllib.load(f)
            for x in LISTS:
                # These become arguments of pacman, systemctl and usermod: a name, never an option or a path.
                if not isinstance(k.get(x, []), list) or any(not isinstance(v, str) or not re.fullmatch(r"[A-Za-z0-9@_][A-Za-z0-9@._+:-]*", v) for v in k.get(x, [])):
                    raise ValueError(f"{x} has to be a list of names")
            if any(not isinstance(k.get(x, ""), str) for x in ("title", "about", "notes")):
                raise ValueError("title, about and notes are text")
            found[name] = {"title": name, "about": "", "notes": "", **LISTS, **k}
        except (OSError, ValueError) as e:
            warn(f"{ui.clean(path)} is left out: {e}")
    return dict(sorted(found.items()))


def pick(all_, name):
    if name not in all_:
        raise Stop(f"there is no kit '{ui.clean(name)}'", f"there are: {', '.join(map(ui.clean, all_))}", 2)
    return all_[name]


def here():
    """Every installed package, and every name one of them stands in for."""
    p = call("pacman", "-Qq", check=False)
    if p.returncode:
        raise Stop("pacman does not say what is installed", "sudo pacman -Dk   checks its records")
    return set(p.stdout.split())


def missing(names):
    """Those of NAMES that neither is installed nor something installed provides."""
    return call("pacman", "-T", *names, check=False).stdout.split() if names else []


def state(name):
    return {} if "/" in name or name.startswith(".") else read_json(f"{STATE}/{name}.json", {})


def run(args):
    opts, rest = ui.options(USAGE, args)
    what, names = (rest[0], rest[1:]) if rest else ("list", [])
    if what == "list" and not names:
        return listing(opts)
    if what not in ("show", "add", "remove", "as-root-add", "as-root-remove"):
        raise Stop(f"entropy kit cannot '{ui.clean(what)}'", "entropy kit --help lists what it can do", 2)
    if not names:
        raise Stop(f"which kit? There are: {', '.join(map(ui.clean, kits()))}", f"entropy kit {what} NAME", 2)
    all_ = kits()
    if what == "remove":                                    # a kit whose file is gone can still be taken away
        names = [n for n in names if n in all_ or state(n) or pick(all_, n)]
    else:
        for n in names:
            pick(all_, n)
    names = list(dict.fromkeys(names))
    return {"show": show, "add": add, "remove": remove, "as-root-add": root_add, "as-root-remove": root_remove}[what](all_, names, opts)


def listing(opts):
    all_ = kits()
    lack = set(missing(sorted({p for k in all_.values() for p in k["packages"] + k["aur"]})))
    counts = {n: sum(p not in lack for p in k["packages"] + k["aur"]) for n, k in all_.items()}
    if opts.get("json"):
        return ui.out_json({"kits": [{"name": n, "title": k["title"], "about": k["about"], "added": bool(state(n)), "installed": counts[n],
                                      "total": len(k["packages"]) + len(k["aur"])} for n, k in all_.items()]})
    if not all_:
        print(f"there are no kits in {' or '.join(FOLDERS)}.")
        return
    room = max(20, ui_width() - 32)
    ui.head("kits")
    ui.table([["[x]" if state(n) else c("dim", "[ ]"), c("pale", ui.clean(n)), ui.cut(k["about"], room),
               c("pale", "added") if state(n) else c("dim", f"{counts[n]} of {len(k['packages']) + len(k['aur'])}")] for n, k in all_.items()], indent=ui.PAD[:4])
    ui.keys(("entropy kit show NAME", "what is in it"), ("entropy kit add NAME", "installs it"))


def ui_width():
    from shutil import get_terminal_size
    return get_terminal_size((100, 24)).columns


def show(all_, names, opts):
    if opts.get("json"):
        return ui.out_json({n: {k: all_[n][k] for k in ("title", "about", "notes", *LISTS)} for n in names})
    import textwrap
    for n in names:
        k = all_[n]
        lack = set(missing(k["packages"] + k["aur"]))
        ui.head(k["title"])
        print(ui.PAD + k["about"])
        for title, items in (("packages", k["packages"]), ("from the AUR", k["aur"]), ("services", k["services"]), ("groups", k["groups"])):
            if items:
                words = textwrap.wrap(" ".join(items), max(40, ui_width() - 16), break_long_words=False, break_on_hyphens=False)
                for i, line in enumerate(words):
                    print(f"  {c('dim', f'{title if not i else str():<13}')} " + " ".join(w if w in lack or title in ("services", "groups") else c("dim", w) for w in line.split()))
        if len(lack) < len(k["packages"] + k["aur"]) and ui.DEPTH[1]:
            print(f"  {'':<13} {c('dim', 'like this: installed already')}")
        for line in k["notes"].strip().split("\n"):
            note(line)


def add(all_, names, opts):
    if os.geteuid() == 0 and not os.environ.get("SUDO_UID"):
        raise Stop("run this as yourself, not as root", "it asks for the password when it needs it, and the AUR refuses root")
    repo = missing(list(dict.fromkeys(p for n in names for p in all_[n]["packages"])))
    aur = [] if opts.get("no-aur") else missing(list(dict.fromkeys(p for n in names for p in all_[n]["aur"])))
    if repo:
        p = call("pacman", "-S", "--print", "--print-format", "%n %s", *repo, check=False)
        if p.returncode:
            words = [x.removeprefix("error: ") for x in p.stderr.split("\n") if x.startswith("error:")]
            raise Stop(f"pacman cannot put this kit together: {'; '.join(words[:3]) or 'it gave no reason'}", "entropy update   first: the package lists may be old")
        sizes = [int(x.split(" ")[1]) for x in p.stdout.splitlines() if x.count(" ") == 1 and x.split(" ")[1].isdigit()]
        ui.head(f"{ui.count(len(sizes), 'package')}, {ui.size(sum(sizes))} to download")
        ui.dim(" ".join(repo))
    if aur:
        ui.head("from the AUR, made by other users. You can check each one first")
        ui.dim(" ".join(aur))
    if not repo and not aur:
        print("everything in it is installed already.")
    elif not ui.confirm(f"add {' and '.join(all_[n]['title'] for n in names)}?", opts.get("yes"), likely=True):
        return 1
    if code := as_root(["kit", "as-root-add", *names]):
        return code
    left = aur
    if aur:
        step("from the AUR")
        if have("yay"):
            loud("yay", "-S", "--needed", *(["--noconfirm"] if opts.get("yes") else []), *aur)
            left = missing(aur)
        if left:
            warn(f"not installed: {' '.join(left)}. Try again with  yay -S {' '.join(left)}")
    for n in names:
        ui.done(f"{all_[n]['title']} is added")
        for line in all_[n]["notes"].strip().split("\n"):
            note(line)
    return 1 if left else 0


def root_add(all_, names, opts):
    root_only()
    before, user = here(), person()
    for n in names:
        k, old = all_[n], state(n)
        # Written before anything is installed, so that a kit that stopped halfway can be removed.
        mine = {"packages": sorted({*old.get("packages", []), *(p for p in k["packages"] + k["aur"] if p not in before)}),
                "services": old.get("services", []), "groups": old.get("groups", [])}
        save = lambda: write(f"{STATE}/{n}.json", dump(mine))
        save()
        want = missing(k["packages"])
        if want and loud("pacman", "-S", "--needed", "--noconfirm", *want):
            raise Stop(f"pacman did not install {k['title']}", "entropy update   brings the package lists up to date; then add the kit again")
        for s in k["services"]:
            if call("systemctl", "is-enabled", s, check=False).stdout.strip() != "enabled":
                step(f"starting {s}, now and with the computer")
                if loud("systemctl", "enable", "--now", s):
                    warn(f"{s} did not start: systemctl status {s}")
                mine["services"].append(s)
        import grp
        for g in k["groups"]:
            try:
                if user.pw_name in grp.getgrnam(g).gr_mem:
                    continue
            except KeyError:
                warn(f"there is no group {g}")
                continue
            if user.pw_uid and call("usermod", "-aG", g, user.pw_name, check=False).returncode == 0:
                mine["groups"].append(g)
        save()


def remove(all_, names, opts):
    installed = here()
    going = {n: [p for p in state(n).get("packages", []) if p in installed] for n in names}
    for n in names:
        if not state(n):
            raise Stop(f"the kit {n} was not added with entropy kit, so there is nothing to take back", "sudo pacman -Rs PACKAGE   removes single packages")
        keep = shared(all_, names)
        going[n] = [p for p in going[n] if p not in keep]
    every = sorted({p for g in going.values() for p in g})
    print(f"to remove: {' '.join(every)}" if every else "nothing it brought is left.")
    note("what another program needs stays, and so do your files and settings.")
    if not ui.confirm(f"remove {' and '.join(all_.get(n, {}).get('title', n) for n in names)}?", opts.get("yes")):
        return 1
    return as_root(["kit", "as-root-remove", *names])


def shared(all_, going):
    """Packages that a kit which stays also lists."""
    return {p for n, k in all_.items() if n not in going and state(n) for p in k["packages"] + k["aur"]}


def root_remove(all_, names, opts):
    root_only()
    user = person()
    for i, n in enumerate(names):
        mine, keep = state(n), shared(all_, names[i:])
        others = [state(m) for m in all_ if m not in names[i:]]
        for s in mine.get("services", []):
            if not any(s in all_[m]["services"] for m in all_ if m not in names[i:] and state(m)):
                call("systemctl", "disable", "--now", s, check=False)
        installed = here()
        packages = [p for p in mine.get("packages", []) if p in installed and p not in keep]
        if packages and loud("pacman", "-Rsu", "--noconfirm", *packages):
            raise Stop(f"pacman did not remove {n}", "the lines above say why; nothing of it was removed")
        for m, other in all_.items():               # a kit that stays inherits what both of them wanted
            if m not in names[i:] and (theirs := state(m)):
                more = {p for p in mine.get("packages", []) if p in other["packages"] + other["aur"]}
                extra = [s for s in mine.get("services", []) if s in other["services"]]
                write(f"{STATE}/{m}.json", dump({**theirs, "packages": sorted({*theirs.get("packages", []), *more}),
                                                 "services": sorted({*theirs.get("services", []), *extra})}))
        for g in mine.get("groups", []):
            if user.pw_uid and not any(g in o.get("groups", []) for o in others):
                call("gpasswd", "-d", user.pw_name, g, check=False)
        os.unlink(f"{STATE}/{n}.json")
        step(f"{all_.get(n, {}).get('title', n)} is gone")


def root_only():
    if os.geteuid() != 0:
        raise Stop("this part needs root", "entropy kit add NAME")


def dump(data):
    import json
    return json.dumps(data)
