# Author: etonedemid
"""entropy adopt: programs, services and settings of the system next to this one, which the installer only lists."""
import fnmatch
import os
import re
import stat
import subprocess

from . import points, ui, update
from .sysu import as_root, busy_lock, have, person, read, read_json, settings, write
from .sysu import run as call
from .ui import Stop, c, note, step, warn

USAGE = """entropy adopt [NAME...]
bring programs, services and settings over from the system next to this one.
The other system is only read. NAME brings just what has that name.

      --only       the same as names alone: entropy adopt --only blender caddy
      --from DIR   where the other system is (default: the one the installer found)
      --dry-run    show the list, change nothing
  -y, --yes        bring everything that is ticked, without asking
      --json       print the list as JSON for programs, change nothing
  -h, --help       this text

a checkpoint of the system comes first: entropy reverse system   goes back to it.
what stays behind, and why, is in /usr/share/entropy/adopt/stays.toml.
"""
HERE = os.environ.get("ENTROPY_ADOPT_HERE", "/").rstrip("/")            # another folder than / only for a dry run
TABLE = os.environ.get("ENTROPY_ADOPT_TABLE", "/usr/share/entropy/adopt/stays.toml")
INSTALLER = os.environ.get("ENTROPY_ADOPT_INSTALLER", "/usr/bin/entropyos-install")
STATE = "/var/lib/entropy/adopt/brought.json"       # programs that came over, so that their settings can follow later
WORK = "/var/cache/entropy-adopt"
VIEW = "/run/entropy-adopt"
UNITS = "etc/systemd/system"
DROPINS = ("etc/modules-load.d", "etc/modprobe.d", "etc/sysctl.d", "etc/udev/rules.d", "etc/tmpfiles.d")
LOCAL = ("usr/local/bin", "usr/local/sbin", "usr/local/lib", "usr/local/share")
SPARE = 2 << 30
CARD = re.compile(r"nvidia|nouveau", re.I)
UNIT = re.compile(r"[^/]+\.(service|timer|socket|path|mount|automount|target|slice|swap)")


def run(args):
    opts, names = ui.options(USAGE, args)
    inner = names[:1] == ["as-root"]
    names = names[1:] if inner else names
    if opts.get("only") and not names:
        raise Stop("which ones? --only wants names", "entropy adopt --dry-run   lists them", 2)
    shown = find(opts.get("from"))
    if opts.get("dry-run") or opts.get("json"):
        plan = Plan(shown, look_into(shown) if os.geteuid() == 0 and not HERE else shown)
        if names:
            plan.only(names)
        return ui.out_json(plan.data()) if opts.get("json") else plan.show()
    if HERE:
        raise Stop("this looks at another folder than the running system", "add --dry-run", 2)
    if os.geteuid() == 0:
        try:
            return bring(shown, names, opts)
        except KeyboardInterrupt:
            raise Stop("stopped. What came over stays", "entropy adopt   goes on with the rest\nentropy reverse system   goes back to before it", 130)
    update.settled()
    if not opts.get("yes") and not ui.tty():
        raise Stop("this needs an answer and there is no terminal to ask in", "add --yes to bring everything that is ticked", 2)
    if why := lists():
        if opts.get("yes"):
            warn(f"{why}, so some programs may not be found. entropy update   brings it up to date")
        else:
            warn(why)
            if ui.confirm("entropy update first?", likely=True) and (code := update.run([])):
                return code
    if os.geteuid() != 0 and not opts.get("yes"):
        ui.title("entropy adopt", f"what the system at {shown} has and this one lacks")
    keep = update.Awake()
    try:
        return as_root(["adopt", "as-root", *(["--yes"] if opts.get("yes") else []), "--from", shown, "--", *names])
    finally:
        keep.stop()


def lists():
    """What is wrong with pacman's lists of what exists, or nothing. New programs built for newer libraries than the
    ones here would not start."""
    import glob
    import time
    found = glob.glob("/var/lib/pacman/sync/*.db")
    if not found:
        raise Stop("pacman has no list of programs yet", "entropy update   brings it; then: entropy adopt")
    if call("pacman", "-Qu", check=False).stdout.strip():
        return "this system is behind its package lists"
    days = int((time.time() - max(map(os.path.getmtime, found))) / 86400)
    return f"the package lists are {days} days old" if days > 6 else ""


# ---- the other system ------------------------------------------------------------------------------------------

def find(given=None):
    """The folder where the other system can be read."""
    if given:
        if not os.path.isdir(f"{given}/var/lib/pacman/local"):
            raise Stop(f"{ui.clean(given)} holds no system that pacman installed", "entropy adopt --from DIR   wants its top folder", 2)
        return os.path.abspath(given)
    for line in read(f"{HERE}/etc/fstab").splitlines():
        x = line.split()
        if len(x) > 3 and not line.startswith("#") and x[2] == "btrfs" and re.fullmatch(r"/[\w.-]+", x[1]) and {"ro", "x-systemd.automount"} <= set(x[3].split(",")):
            if os.path.isdir(f"{x[1]}/var/lib/pacman/local"):       # looking wakes the mount
                return x[1]
            if os.path.isdir(f"{x[1]}/usr"):
                raise Stop(f"the system at {x[1]} was not installed by pacman", "entropy adopt reads Arch, CachyOS and their like")
    raise Stop("there is no other system next to this one", "entropy adopt --from DIR   reads one from elsewhere")


def look_into(shown):
    """The other system with its cache, as one read-only folder that only this program and what it starts can see. Its
    cache is often a subvolume of its own, which the installer's /etc/fstab does not mount."""
    os.unshare(os.CLONE_NEWNS)
    call("mount", "--make-rslave", "/")             # what the system mounts meanwhile still arrives here
    os.makedirs(VIEW, mode=0o700, exist_ok=True)
    call("mount", "--bind", shown, VIEW)
    call("mount", "-o", "remount,bind,ro", VIEW)
    for line in read(f"{VIEW}/etc/fstab").splitlines():
        x = line.split()
        if len(x) > 3 and not line.startswith("#") and x[2] == "btrfs" and x[1].startswith(("/var", "/usr", "/opt", "/etc")) and os.path.isdir(VIEW + x[1]) and not os.listdir(VIEW + x[1]):
            if sub := next((o for o in x[3].split(",") if o.startswith(("subvol=", "subvolid="))), None):
                call("mount", "-t", "btrfs", "-o", f"ro,{sub}", x[0], VIEW + x[1], check=False)
    return VIEW


def fields(text):
    return {k: v.split("\n") if v else [] for k, v in re.findall(r"^%(\w+)%\n(.*?)(?:\n\n|\n?\Z)", text, re.M | re.S)}


def local(root):
    """What pacman knows about every package installed in ROOT."""
    found, base = {}, f"{root}/var/lib/pacman/local"
    for d in sorted(os.listdir(base)):
        f = fields(read(f"{base}/{d}/desc"))
        if f.get("NAME"):
            one = lambda k, other="": (f.get(k) or [other])[0]
            found[f["NAME"][0]] = {"version": one("VERSION"), "arch": one("ARCH", "any"), "about": one("DESC"), "size": int(one("SIZE", "0") or 0), "explicit": one("REASON", "0") == "0",
                                   "depends": f.get("DEPENDS", []), "provides": f.get("PROVIDES", []), "conflicts": f.get("CONFLICTS", []), "at": f"{base}/{d}"}
    return found


def bare(name):
    return re.split("[<>=]", name)[0].strip()


def pac(*args, **kw):
    """pacman, asked about the system here."""
    where = ["--root", HERE, "--dbpath", f"{HERE}/var/lib/pacman", "--config", f"{HERE}/etc/pacman.conf"] if HERE else []
    return call("pacman", *args[:1], *where, *args[1:], check=False, **kw)


def pacman_says(p):
    """Why pacman did not do it, in one line."""
    lines = [re.sub(r"^(error|:: )\s*:?\s*", "", x) for x in (p.stderr or "").splitlines() if x.startswith(("error:", ":: "))]
    lines = [x.split(": ", 1)[-1] for x in (p.stderr or "").splitlines() if "exists in filesystem" in x or "exists in both" in x] + lines
    vague = re.compile(r"failed to (prepare|commit) transaction|could not satisfy dependencies|conflicting dependencies|unresolvable package conflicts|failed to retrieve some files", re.I)
    sharp = [x for x in lines if not vague.search(x)]
    return ui.cut((sharp or lines or ["pacman gave no reason"])[0], 160)


def sort_out(names, attempt):
    """Try all NAMES at once, and where that fails the halves, so that a bad one is found and the others go through.
    ATTEMPT returns why it did not work, or nothing. Returns {name: why}."""
    if not names or not (why := attempt(names)):
        return {}
    if len(names) == 1:
        return {names[0]: why}
    half = len(names) // 2
    return {**sort_out(names[:half], attempt), **sort_out(names[half:], attempt)}


# ---- files ---------------------------------------------------------------------------------------------------------

def weigh(path, seconds=8):
    """Bytes in a file or folder, or None when that takes too long or is not ours to see."""
    import time
    end, total, inner = time.monotonic() + seconds, 0, [path]
    try:
        while inner:
            p = inner.pop()
            s = os.lstat(p)
            if stat.S_ISDIR(s.st_mode):
                inner += [e.path for e in os.scandir(p)]
            else:
                total += s.st_size
            if time.monotonic() > end:
                return None
    except OSError:
        return None
    return total


def same(a, b):
    """Two files, or two links, with the same in them."""
    s, t = os.lstat(a), os.lstat(b)
    if stat.S_IFMT(s.st_mode) != stat.S_IFMT(t.st_mode):
        return False
    if stat.S_ISLNK(s.st_mode):
        return os.readlink(a) == os.readlink(b)
    if not stat.S_ISREG(s.st_mode) or s.st_size != t.st_size:
        return False
    try:
        with open(a, "rb") as f, open(b, "rb") as g:
            while x := f.read(1 << 20):
                if x != g.read(1 << 20):
                    return False
            return True
    except PermissionError:
        return True                                 # as root it is looked at for real


def md5(path):
    import hashlib
    try:
        with open(path, "rb") as f:
            return hashlib.file_digest(f, lambda: hashlib.md5(usedforsecurity=False)).hexdigest()
    except OSError:
        return None


def tidy(path):
    """PATH from / on without the links every system has at its top: /bin/sh is usr/bin/sh."""
    path = os.path.normpath(path).lstrip("/")
    for a, b in (("bin/", "usr/bin/"), ("sbin/", "usr/bin/"), ("lib/", "usr/lib/"), ("lib64/", "usr/lib/"), ("usr/sbin/", "usr/bin/"), ("usr/lib64/", "usr/lib/")):
        if path.startswith(a):
            return b + path[len(a):]
    return path


def words(line):
    """The words of a line of a unit file, the way systemd splits it."""
    import shlex
    line = re.sub(r"\\x([0-9a-fA-F]{2})", lambda m: chr(int(m[1], 16)) if m[1] != "20" else "\0", line)
    try:
        found = shlex.split(line)
    except ValueError:
        found = line.split()
    return [w.replace("\0", " ") for w in found]


def unit_text(text):
    """{setting: [values]} of a unit file; what a drop-in empties counts too, so nothing it names is missed."""
    found = {}
    for line in re.sub(r"\\\n\s*", " ", text).splitlines():
        k, eq, v = line.partition("=")
        if eq and v.strip() and not k.lstrip().startswith(("#", ";")):
            found.setdefault(k.strip(), []).append(v.strip())
    return found


# ---- what there is to bring --------------------------------------------------------------------------------------------

class Plan:
    """What the other system has and this one lacks. SHOWN is where a person finds it, OLD where this program reads it."""

    def __init__(self, shown, old):
        import tomllib
        self.shown, self.old = shown, old
        names = settings(f"{old}/etc/os-release" if not os.path.islink(f"{old}/etc/os-release") else f"{old}/usr/lib/os-release")
        self.name = names.get("PRETTY_NAME") or names.get("NAME") or "the other system"
        try:
            with open(TABLE, "rb") as f:
                self.table = tomllib.load(f)
        except (OSError, ValueError) as e:
            raise Stop(f"{TABLE} cannot be read: {e}", "sudo pacman -S entropy-core   brings it back")
        self.theirs, self.ours = local(old), local(HERE)
        self.lists = {n: read(f"{p['at']}/files") for n, p in self.theirs.items()}
        self.groups = [{"title": t, "key": k, "rows": [], "open": False} for k, t in (
            ("repo", "programs, from the repositories"), ("foreign", f"programs, from {self.name} itself"), ("service", "services of your own"),
            ("tool", "tools in /usr/local"), ("setting", "settings"), ("stays", "stays behind"))]
        self.differs = []
        self.programs()
        self.files()
        for g in self.groups:
            g["rows"].sort(key=lambda r: (r["why"] if g["key"] == "stays" else "", r["cells"][0].lower()))
            g["open"] = 0 < len(g["rows"]) <= 14 and g["key"] != "stays"
            g["about"] = lambda rows, key=g["key"]: self.sum_up(key, rows)

    def add(self, key, kind, name, about, size, why="", never=False, label="", **more):
        group = next(g for g in self.groups if g["key"] == ("stays" if why else key))
        text = why if not about else f"{why}: {about}" if why else about
        group["rows"].append({"on": not why, "fixed": never, "why": why, "kind": kind, "name": name, "about": about, "size": size, "cells": [ui.clean(label or name), text, ui.size(size) if size else ""], **more})

    def reason(self, part, name):
        for why, patterns in self.table.get(part, {}).items():
            if any(fnmatch.fnmatchcase(name, p) for p in patterns):
                return why
        return ""

    def owner(self, path):
        """The package of the other system that PATH belongs to."""
        return next((n for n, t in self.lists.items() if f"\n{path}\n" in t), None)

    # -- packages

    def programs(self):
        have_ = set(self.ours) | {bare(x) for p in self.ours.values() for x in p["provides"]}
        want = [n for n, p in self.theirs.items() if p["explicit"] and n not in have_]
        self.known = {}
        for line in pac("-Sl").stdout.splitlines():
            repo, name = line.split(" ")[:2]
            self.known.setdefault(name, repo)
        repo, foreign = [n for n in want if n in self.known], [n for n in want if n not in self.known]
        info = self.about(repo)
        clash = self.clashes({**{n: (i["provides"], i["conflicts"]) for n, i in info.items()}, **{n: (self.theirs[n]["provides"], self.theirs[n]["conflicts"]) for n in foreign}})
        comes = lambda n: any(fnmatch.fnmatchcase(n, p) for p in self.table.get("comes", []))
        why = {n: "" if comes(n) else self.reason("packages", n) for n in want}
        why = {n: w or (f"does not go together with {clash[n]}" if n in clash else "") for n, w in why.items()}
        self.sizes = {}
        bad = sort_out([n for n in repo if not why[n]], self.reckon)
        sort_out([n for n in repo if why[n]], self.reckon)
        self.links = self.enabled()
        for n in repo:
            p, down = self.theirs[n], self.sizes.get(n, 0)
            i = info.get(n) or {"about": p["about"], "installed": p["size"]}
            self.add("repo", "package", n, i["about"], i["installed"], why[n] or bad.get(n, ""), source=self.known[n], download=down, **self.follows(n))
        elsewhere = self.elsewhere(foreign)
        for n in foreign:
            p, f = self.theirs[n], self.file_of(n)
            text = p["about"] + (f" (from {elsewhere[n]}, which is not set up here)" if elsewhere.get(n) and elsewhere[n] not in self.known.values() else "")
            self.add("foreign", "package", n, text, os.path.getsize(f) if f else p["size"], why[n], source="", download=0, **self.follows(n))

    def about(self, names):
        """What the repositories say about NAMES."""
        found = {}
        for block in pac("-Si", *names).stdout.split("\n\n") if names else []:
            f = {k.strip(): v for k, v in re.findall(r"^(\S[^:\n]*?)\s*: (.*(?:\n {4,}.*)*)", block, re.M)}
            several = lambda k: [] if f.get(k, "None").strip() == "None" else f[k].split()
            if f.get("Name"):
                number, unit = (f.get("Installed Size", "0 B").replace(",", ".").split() + ["B"])[:2]
                found.setdefault(f["Name"].strip(), {"about": f.get("Description", "").strip(), "provides": several("Provides"), "conflicts": several("Conflicts With"),
                                                     "installed": float(number) * 1024 ** ("B", "KiB", "MiB", "GiB").index(unit)})
        return found

    def clashes(self, new):
        """{name: the package here it cannot live beside}"""
        named = sorted({x for _, conflicts in new.values() for x in conflicts})
        free = set(pac("-T", *named).stdout.split()) if named else set()
        stands = {}
        for n, p in self.ours.items():
            for x in (n, *p["provides"]):
                stands.setdefault(bare(x), n)
        found = {n: stands.get(bare(x), bare(x)) for n, (_, conflicts) in new.items() for x in conflicts if x not in free and bare(x) in stands}
        against = {bare(x): n for n, p in self.ours.items() for x in p["conflicts"] if "<" not in x and ">" not in x and "=" not in x}
        return {**{n: against[x] for n, (provides, _) in new.items() for x in (n, *map(bare, provides)) if x in against and against[x] != n}, **found}

    def caches(self):
        return [x for x in (f"{HERE}/var/cache/pacman/pkg", f"{self.old}/var/cache/pacman/pkg") if os.path.isdir(x)]

    def cache_args(self):
        return [a for x in self.caches() for a in ("--cachedir", x)]

    def reckon(self, names):
        """Ask pacman what installing NAMES would load, and remember the sizes."""
        p = pac("-S", "--print", "--print-format", "%n %s", *self.cache_args(), "--needed", "--", *names)
        if p.returncode:
            return pacman_says(p)
        self.sizes.update({n: int(s) for n, s in (x.split(" ") for x in p.stdout.splitlines() if re.fullmatch(r"\S+ \d+", x))})
        return ""

    def elsewhere(self, names):
        """{name: the other system's repository it came from}"""
        found, base = {}, f"{self.old}/var/lib/pacman/sync"
        for db in sorted(os.listdir(base)) if names and os.path.isdir(base) else []:
            if db.endswith(".db"):
                there = {re.sub(r"-[^-]+-[^-]+/?$", "", x) for x in call("bsdtar", "-tf", f"{base}/{db}", check=False).stdout.splitlines()}
                found.update({n: db[:-3] for n in names if n in there and n not in found})
        return found

    def file_of(self, name):
        """The package file the other system installed NAME from, if somebody kept it."""
        p, home = self.theirs[name], person().pw_dir
        ends = f"{name}-{p['version']}-{p['arch']}.pkg.tar"
        places = [*self.caches(), f"{home}/.cache/yay/{name}", f"{home}/.cache/paru/clone/{name}"]
        for up in (f"{home}/.cache/yay", f"{home}/.cache/paru/clone"):          # one recipe can make several packages
            places += [e.path for e in os.scandir(up) if e.is_dir()] if os.path.isdir(up) else []
        for d in places:
            for end in ("", ".zst", ".xz", ".gz", ".bz2", ".lz4"):
                if os.path.isfile(f"{d}/{ends}{end}"):
                    return f"{d}/{ends}{end}"
        return None

    def follows(self, name):
        """What comes with a program: settings the person changed, and services that start by themselves."""
        text = "\n" + self.lists[name] + "\n"
        on = [u for u in self.links if f"\nusr/lib/systemd/system/{u}\n" in text or f"\nusr/lib/systemd/system/{re.sub(r'@[^.]*', '@', u)}\n" in text]
        return {"settings": self.changed(name), "enable": on}

    def changed(self, name):
        """The settings files of a package that are not as it brought them, and those only root can compare."""
        found = []
        for line in fields(self.lists[name]).get("BACKUP", []):
            path, _, was = line.partition("\t")
            if os.path.isfile(f"{self.old}/{path}") and md5(f"{self.old}/{path}") != was:
                found.append(path)
        return found

    def enabled(self):
        """Units the other system starts by itself."""
        found, top = set(), f"{self.old}/{UNITS}"
        for d in os.listdir(top) if os.path.isdir(top) else []:
            if d.endswith((".wants", ".requires", ".upholds")) and os.path.isdir(f"{top}/{d}"):
                found |= {n for n in os.listdir(f"{top}/{d}") if UNIT.fullmatch(n)}
        return found

    # -- files no package owns

    def files(self):
        self.owned = {x for t in self.lists.values() for x in re.findall(r"^(?:usr/local/|etc/(?:systemd/system|modules-load\.d|modprobe\.d|sysctl\.d|udev/rules\.d|tmpfiles\.d)/).*[^/\n]$", t, re.M)}
        self.taken = set()
        self.services()
        self.tools()
        self.drop_ins()

    def lacking(self, path):
        """(the topmost parts of PATH that are missing here, files that are here with something else in them)"""
        o, h = f"{self.old}/{path}", f"{HERE}/{path}"
        folder = os.path.isdir(o) and not os.path.islink(o)
        if folder and (os.path.isdir(h) or any(x.startswith(path + "/") for x in self.owned)):
            try:
                found = [self.lacking(f"{path}/{n}") for n in sorted(os.listdir(o))]
            except OSError:
                return [], []
            return [x for a, _ in found for x in a], [x for _, b in found for x in b]
        if path in self.owned or folder and not any(files for _, _, files in os.walk(o)):
            return [], []
        if not os.path.lexists(h):
            return [path], []
        return [], [] if same(o, h) else [path]

    def refused(self, path, size):
        """True when the table keeps a file back; it is on the list then, with the reason."""
        why, never = self.reason("never", path), True
        if not why and path.startswith("etc/") and CARD.search(read(f"{self.old}/{path}")):
            why = "the installer sets the card up"
        if not why:
            why, never = self.reason("files", path), False
        if why:
            self.add("tool", "files", path.removeprefix("usr/local/") if path.startswith("usr/local/") else "/" + path, "/" + path, size, why, never, label=os.path.basename(path), paths=[path])
        return bool(why)

    def services(self):
        top = f"{self.old}/{UNITS}"
        own = [n for n in sorted(os.listdir(top)) if UNIT.fullmatch(n) and f"{UNITS}/{n}" not in self.owned and os.path.isfile(f"{top}/{n}") and not os.path.islink(f"{top}/{n}")]
        sets = {}
        for n in own:
            sets.setdefault(re.sub(r"@?\.\w+$", "", n), []).append(n)
        for stem, units in sets.items():
            self.service(stem, units)

    def service(self, stem, units):
        top, paths, needs, data, users, trouble = f"{self.old}/{UNITS}", [], [], [], [], ""
        files = [f"{UNITS}/{n}" for n in units] + [f"{UNITS}/{n}.d" for n in units if os.path.isdir(f"{top}/{n}.d")]
        self.taken.update(files)
        if any([self.refused(x, 0) for x in files[:1]]):
            return
        inside = [os.path.join(d, f) for x in files for d, _, fs in os.walk(f"{self.old}/{x}") for f in fs if f.endswith(".conf")]
        said = {}
        for text in [read(f"{self.old}/{UNITS}/{n}") for n in units] + [read(x) for x in inside]:
            for k, v in unit_text(text).items():
                said.setdefault(k, []).extend(v)
        for k, values in said.items():
            if not (k.startswith("Exec") or k in ("EnvironmentFile", "WorkingDirectory", "RootDirectory", "LoadCredential")):
                continue
            for v in values:
                for i, w in enumerate(words(v)):
                    program = k.startswith("Exec") and i == 0
                    w = w.lstrip("-@:+!|") if i == 0 else w.split("=", 1)[-1] if "=/" in w else w
                    if program and "/" not in w:
                        w = next((f"/{d}/{w}" for d in ("usr/local/sbin", "usr/local/bin", "usr/bin") if os.path.lexists(f"{self.old}/{d}/{w}")), "/usr/bin/" + w)
                    if not w.startswith("/") or "%" in w or w == "/":
                        continue
                    trouble = self.named(tidy(w), program, paths, needs, data) or trouble
        for n in list(paths):                       # /usr/local/bin/x and its /usr/local/lib/x
            for d in ("lib", "share"):
                beside = f"usr/local/{d}/{os.path.basename(n)}"
                if n.startswith("usr/local/") and os.path.isdir(f"{self.old}/{beside}"):
                    paths.append(beside)
        dynamic = said.get("DynamicUser", ["no"])[-1].lower() in ("yes", "true", "1", "on")
        for k in ("User", "Group"):
            for who in {v for v in said.get(k, []) if "%" not in v and not v.isdigit()} if not dynamic else ():
                users.append((k.lower(), who))
                trouble = self.account(k.lower(), who, data) or trouble
        data += [f"var/lib/{'private/' if dynamic else ''}{w}" for v in said.get("StateDirectory", []) for w in v.split() if "%" not in w]
        paths = list(dict.fromkeys([*files, *paths]))
        self.taken.update(paths)
        new, other = self.compare(paths)
        if not new and not other:
            return
        self.differs += other
        size = sum(weigh(f"{self.old}/{x}") or 0 for x in new)
        if any(x.startswith(UNITS) for x in other):
            return                                  # a service here has that name already; it stays as it is
        taken = next((n for n in units if os.path.lexists(f"{HERE}/usr/lib/systemd/system/{n}")), None)
        why = f"broken there too: {trouble}" if trouble else f"replaces Entropy's own {taken}" if taken else ""
        on = [u for u in units if u in self.links]
        about = ", ".join(filter(None, [" and ".join(dict.fromkeys(u.rsplit(".", 1)[1] for u in units)), "with " + ", ".join("/" + ui.clean(x) for x in paths[len(files):]) if len(paths) > len(files) else "",
                                        "starts by itself" if on else "switched off there"]))
        data = [(x, weigh(f"{self.old}/{x}", 20)) for x in dict.fromkeys(data) if os.path.isdir(f"{self.old}/{x}") and not self.owner(x + "/")]
        self.add("service", "service", stem, about, size, why, paths=new, units=units, enable=on, users=users, data=[d for d in data if d[1] != 0], needs=needs)

    def named(self, path, program, paths, needs, data):
        """One path a unit names: does it come along, belong to a program, or hold data? Returns what is wrong with it."""
        o = f"{self.old}/{path}"
        if path.startswith(("home/", "dev/", "proc/", "sys/", "run/", "tmp/")):
            return ""                               # the home is shared, the others are not files to bring
        if not os.path.lexists(o):
            return f"there is no /{ui.clean(path)}" if program else ""
        if package := self.owner(path):
            if package not in self.ours and package not in needs:
                needs.append(package)
        elif path.startswith(("var/", "srv/", "root/", "mnt/")):
            if os.path.isdir(o) and path.startswith(("var/", "srv/")):
                data.append(path)
        elif not os.path.isdir(o) or path.startswith(("usr/local/", "opt/")) and path not in LOCAL:
            paths.append("/".join(path.split("/")[:2]) if path.startswith("opt/") else path)
        return ""

    def account(self, kind, name, data):
        """The user a service runs as. Returns why it cannot be made here."""
        import grp
        import pwd
        there = next((x for x in rows(f"{self.old}/etc/{'passwd' if kind == 'user' else 'group'}") if x[0] == name), None)
        if kind == "user" and there and len(there) > 5 and there[5].startswith(("/usr/share/", "/var/lib/", "/srv/", "/opt/")):
            data.append(there[5].lstrip("/"))
        try:
            (pwd.getpwnam if kind == "user" else grp.getgrnam)(name)
            return ""
        except KeyError:
            if not there:
                return f"there is no {kind} {ui.clean(name)}"
            return f"it runs as {ui.clean(name)}, a person who has no account here" if 1000 <= int(there[2]) < 60000 else ""

    def compare(self, paths):
        found = [self.lacking(x) for x in paths]
        return list(dict.fromkeys(x for a, _ in found for x in a)), list(dict.fromkeys(x for _, b in found for x in b))

    def tools(self):
        sets = {}
        for d in LOCAL:
            for x in sorted(os.listdir(f"{self.old}/{d}")) if os.path.isdir(f"{self.old}/{d}") and not os.path.islink(f"{self.old}/{d}") else []:
                new, other = self.lacking(f"{d}/{x}") if f"{d}/{x}" not in self.taken else ([], [])
                self.differs += other
                for n in new:                       # a program and its folder of the same name are one thing
                    whole = n == f"{d}/{x}"
                    sets.setdefault(x if whole and (d.endswith("bin") or x in sets) else n.removeprefix("usr/local/"), []).append(n)
        for name, paths in sets.items():
            size = sum(weigh(f"{self.old}/{x}") or 0 for x in paths)
            if not self.refused(paths[0], size):
                hides = os.path.dirname(paths[0]).endswith("bin") and os.path.lexists(f"{HERE}/usr/bin/{name}")
                self.add("tool", "files", name, ", ".join("/" + ui.clean(x) for x in paths), size, f"hides Entropy's own {name}" if hides else "", label=os.path.basename(name), paths=paths)

    def drop_ins(self):
        for d in DROPINS:
            for x in sorted(os.listdir(f"{self.old}/{d}")) if os.path.isdir(f"{self.old}/{d}") else []:
                new, other = self.lacking(f"{d}/{x}")
                self.differs += other
                for n in new:
                    if not self.refused(n, os.lstat(f"{self.old}/{n}").st_size):
                        self.add("setting", "files", "/" + n, "/" + n, weigh(f"{self.old}/{n}") or 0, label=os.path.basename(n), paths=[n])
        top, coming = f"{self.old}/{UNITS}", {r["name"] for r in self.rows() if r["on"]}
        for x in sorted(os.listdir(top)):
            if x.endswith(".d") and f"{UNITS}/{x}" not in self.taken and os.path.isdir(f"{top}/{x}"):
                new, other = self.lacking(f"{UNITS}/{x}")
                self.differs += other
                for n in new:
                    if not self.refused(n, 0):
                        who = self.owner(f"usr/lib/systemd/system/{x[:-2]}")
                        self.add("setting", "files", "/" + n, "/" + n, weigh(f"{self.old}/{n}") or 0, label=x if n.endswith(x) else os.path.basename(n), why=
                                 "" if who in coming or who in self.ours else "for a service that is not here", paths=[n])
        for n in read_json(STATE, {}).get("packages", []) if not HERE else []:          # an earlier run stopped before these
            if n in self.ours and n in self.theirs:
                left = [x for x in self.changed(n) if untouched(self.ours[n], x) and not (os.path.exists(f"/{x}") and same(f"{self.old}/{x}", f"/{x}"))]
                if left:
                    self.add("setting", "package-settings", f"{n} settings", ", ".join("/" + x for x in left), sum(weigh(f"{self.old}/{x}") or 0 for x in left), settings=left, package=n)

    # -- the list

    def rows(self):
        return [r for g in self.groups for r in g["rows"]]

    def only(self, names):
        all_ = self.rows()
        for n in names:
            hits = [r for r in all_ if n in (r["name"], "/" + r["name"], os.path.basename(r["name"])) or n in r.get("units", ())]
            if not hits:
                raise Stop(f"{ui.clean(n)} is here already" if n in self.ours else f"{self.name} has nothing called {ui.clean(n)} that is missing here", "entropy adopt --dry-run   lists what there is", 2)
            if hits[0]["fixed"]:
                raise Stop(f"{ui.clean(n)} stays: {hits[0]['why']}", "", 2)
            hits[0]["picked"] = True
        for g in self.groups:
            g["rows"] = [r for r in g["rows"] if r.pop("picked", False)]
            for r in g["rows"]:
                r["on"] = True

    def sum_up(self, key, rows):
        on = [r for r in rows if r["on"]]
        load = sum(self.sizes.get(r["name"], 0) for r in on) if key == "repo" else sum(r["size"] for r in on)
        if key == "stays" and len(on) < len(rows):
            return f"{len(rows)}" + (f", {len(on)} ticked" if on else "")
        return f"{len(on)} of {len(rows)}" + (f", {ui.size(load)} to {'download' if key == 'repo' else 'copy'}" if load else "")

    def foot(self):
        on = [r for r in self.rows() if r["on"]]
        down, more = sum(r.get("download", 0) for r in on), sum(r["size"] for r in on if not r.get("source"))
        return f"{ui.count(len(on), 'thing')}: about {ui.size(down)} to download, {ui.size(more)} to copy, {ui.size(free())} free"

    def exact(self):
        """(bytes to download, bytes to copy, bytes it all needs at most) for what is ticked."""
        on = [r for r in self.rows() if r["on"]]
        repo = [r["name"] for r in on if r.get("source")] + [x for r in on for x in r.get("needs", ()) if x in self.known]
        self.sizes = {}
        sort_out(repo, self.reckon)
        down, installed = sum(self.sizes.values()), sum(i["installed"] for i in self.about(list(self.sizes)).values())
        foreign = [self.theirs[r["name"]]["size"] for r in on if r["kind"] == "package" and not r["source"]]
        files = sum(r["size"] for r in on if r["kind"] != "package")
        # A package file is written once more before it is installed, one at a time; own files share their space.
        return down, sum(r["size"] for r in on if not r.get("source")), int(down + installed + sum(foreign) + max(foreign, default=0) + files)

    def show(self):
        ui.title("entropy adopt", f"{self.name}, at {self.shown}")
        for g in self.groups:
            if not g["rows"]:
                continue
            print()
            ui.head(f"{g['title']}  {c('pale', g['about'](g['rows']))}")
            if g["key"] == "stays" and not g["rows"][0]["on"]:
                for why in dict.fromkeys(r["why"] for r in g["rows"]):
                    some = [r for r in g["rows"] if r["why"] == why]
                    ui.dim(f"{why}: " + ", ".join(ui.clean(r["name"]) for r in some))
                continue
            from shutil import get_terminal_size
            wide, name = get_terminal_size((100, 24)).columns, min(34, max(ui.width(r["cells"][0]) for r in g["rows"]))
            for r in g["rows"]:
                a, b, size_ = r["cells"]
                b = ui.cut(b, max(10, wide - name - 30))
                print(f"    {'[x]' if r['on'] else '[ ]'}  {c('pale' if r['on'] else 'dim', ui.cut(a, name))}{' ' * (name - ui.width(ui.cut(a, name)) + 2)}{c('dim', b)}{' ' * max(2, wide - name - 28 - ui.width(b))}{size_:>8}".rstrip())
                if r["on"]:
                    self.beside(r)
        self.different()
        down, more, need = self.exact()
        print()
        ui.head(f"{ui.size(down)} to download, {ui.size(more)} to copy")
        ui.dim(f"{ui.size(need)} on the disk, {ui.size(free())} free")
        if os.geteuid() and not self.caches()[1:]:
            ui.dim("the other system's own package files are not visible without sudo, so less may be downloaded")

    def beside(self, r):
        pad = "         "
        if r.get("settings") and r["kind"] == "package":
            ui.dim(pad + "with your settings: " + ", ".join("/" + x + ("" if os.access(f"{self.old}/{x}", os.R_OK) else " (only sudo can compare it)") for x in r["settings"]))
        if r.get("enable") and r["kind"] == "package":
            ui.dim(pad + "starts by itself: " + ", ".join(r["enable"]))
        for path, size_ in r.get("data", ()):
            ui.dim(pad + f"its data stays at {self.shown.rstrip('/')}/{path}" + (f", {ui.size(size_)}" if size_ else ""))

    def different(self):
        if self.differs:
            print()
            ui.head(f"yours here differs, and stays  {c('pale', len(self.differs))}")
            for x in self.differs:
                ui.dim("/" + ui.clean(x))

    def data(self):
        keep = ("name", "about", "size", "why", "source", "download", "settings", "enable", "units", "needs")
        down, more, need = self.exact()
        return {"system": self.name, "at": self.shown, "waiting": sum(r["on"] for r in self.rows()), "programs": sum(r["on"] and r["kind"] == "package" for r in self.rows()),
                "download": down, "copy": more, "needs": need, "free": free(), "differs": ["/" + x for x in self.differs],
                "groups": [{"key": g["key"], "title": g["title"], "rows": [{"ticked": r["on"], "never": r["fixed"], **{k: r[k] for k in keep if k in r}, **({"paths": ["/" + x for x in r["paths"]]} if "paths" in r else {})}
                                                                            for r in g["rows"]]} for g in self.groups]}


def rows(path):
    return [x.split(":") for x in read(path).splitlines() if x and not x.startswith("#")]


def free():
    s = os.statvfs(HERE or "/")
    return s.f_bavail * s.f_frsize


def untouched(package, path):
    """Is the settings file PATH here missing, or still as the package brought it?"""
    was = dict(x.partition("\t")[::2] for x in fields(read(f"{package['at']}/files")).get("BACKUP", []))
    return not os.path.lexists(f"/{path}") or md5(f"/{path}") == was.get(path)


# ---- bringing it, as root ------------------------------------------------------------------------------------------

def bring(shown, names, opts):
    lock = busy_lock("update")
    if not lock:
        raise Stop("an update, or going back with the system, is running", "wait until it is done")
    update.unlocked()
    from shutil import rmtree
    rmtree(WORK, ignore_errors=True)                # what a run that was cut short left
    ui.progress(f"looking at {shown}")
    plan = Plan(shown, look_into(shown))
    ui.progress("")
    if names:
        plan.only(names)
    if not any(not r["fixed"] and r["why"] == "" for r in plan.rows()) and not names:
        plan.different()
        ui.done(f"nothing of {plan.name} is missing here")
        return 0
    ask = not opts.get("yes")
    while True:
        if ask and not names and not ui.tick("entropy adopt", f"{plan.name}, at {shown}", [g for g in plan.groups if g["rows"]], plan.foot):
            note("nothing was changed.")
            return 1
        on = [r for r in plan.rows() if r["on"]]
        if not on:
            note("nothing is ticked, so nothing was changed.")
            return 0
        down, more, need = plan.exact()
        if need + SPARE <= free():
            break
        full = Stop(f"the disk is too full: this needs {ui.size(need)} with {ui.size(SPARE)} to spare, and {ui.size(free())} are free", "take less, or make room: sudo pacman -Sc, entropy reverse prune")
        if not ask or names:
            raise full
        ui.complain(full)
        if not ui.confirm("choose again?", likely=True):
            return 1
    ui.title("entropy adopt", f"{plan.name}, at {shown}")
    print()
    for g in plan.groups:
        if some := [r for r in g["rows"] if r["on"]]:
            ui.head(f"{g['title']}  {c('pale', len(some))}")
            ui.dim(ui.cut(", ".join(r["cells"][0] for r in some), 600))
    plan.different()
    print()
    if not ui.confirm(f"bring {ui.count(len(on), 'thing')}? {ui.size(down)} to download, {ui.size(more)} to copy", opts.get("yes"), likely=True):
        note("nothing was changed.")
        return 1
    if points.base("system"):
        p = points.mark("system", f"before bringing {ui.count(len(on), 'thing')} from {plan.name}", "update")
        ui.done(f"checkpoint {p['id']}")
        back = f"entropy reverse system {p['id']}   goes back to before it"
    else:
        warn("the system has no checkpoints on this disk, so this cannot be taken back.")
        back = ""
    old = read_json(STATE, {}).get("packages", [])
    write(STATE, __import__("json").dumps({"packages": sorted({*old, *(r["name"] for r in on if r["kind"] == "package")})}))
    try:
        return Bringing(plan, on).go(back)
    finally:
        rmtree(WORK, ignore_errors=True)


class Bringing:
    def __init__(self, plan, on):
        self.plan, self.on, self.failed, self.notes = plan, on, {}, []
        self.errors = f"{WORK}/errors"

    def go(self, back):
        os.makedirs(WORK, mode=0o755, exist_ok=True)
        packages = [r for r in self.on if r["kind"] == "package"]
        self.from_repositories(list(dict.fromkeys([r["name"] for r in packages if r["source"]] + [x for r in self.on for x in r.get("needs", ()) if x in self.plan.known])))
        for r in packages:
            if not r["source"]:
                self.foreign(r["name"])
        self.here = local("")
        for r in packages:
            if r["name"] in self.here:
                self.failed.pop(r["name"], None)
                self.settle(r["name"], r["settings"])
                self.enable(r["name"], r["enable"])
            else:
                self.failed.setdefault(r["name"], "pacman did not install it")
        for r in self.on:
            if r["kind"] == "package-settings":
                self.settle(r["package"], r["settings"])
            elif r["kind"] != "package":
                self.try_(r["name"], lambda: self.service(r) if r["kind"] == "service" else self.copy_all(r["paths"]))
        call("systemctl", "daemon-reload", check=False)
        return self.tell(back)

    def try_(self, name, work):
        """What goes wrong with one thing does not stop the others."""
        try:
            if why := work():
                self.failed[name] = why
        except Stop as e:
            self.failed[name] = str(e)
        except OSError as e:
            self.failed[name] = f"{ui.clean(e.filename) + ': ' if e.filename else ''}{e.strerror or e}"

    # -- programs

    def pacman(self, args, quiet=True):
        """Why pacman did not do it, or nothing."""
        with open(self.errors, "w") as err:
            code = update.pacman_real([args[0], "--noconfirm", *self.plan.cache_args(), *args[1:]], stderr=err, env_more={"LC_ALL": "C.UTF-8"}, **({"stdout": subprocess.DEVNULL} if quiet else {}))
        if not code:
            return ""
        said = read(self.errors)
        self.unreachable = bool(re.search(r"failed retrieving file|failed to retrieve|Could not resolve|Failed to connect", said))
        return pacman_says(subprocess.CompletedProcess([], code, "", said))

    def from_repositories(self, names):
        if not names:
            return
        step(f"{ui.count(len(names), 'program')} from the repositories")
        first = [True]

        def attempt(some):
            loud = bool(first) and first.pop()      # the later tries, which only look for the bad one, say one line
            if not loud:
                ui.progress(f"trying {ui.cut(', '.join(some), 60)}")
            why = self.pacman(["-S", "--needed", "--", *some], quiet=not loud)
            ui.progress("")
            if why and self.unreachable:
                # What did not arrive cannot be had now. What did arrive, or was in a cache, goes on without it.
                self.unreachable = False
                lacking = {}
                for n in some:
                    self.plan.sizes = {}
                    if why_not := self.plan.reckon([n]):
                        lacking[n] = why_not
                    elif sum(self.plan.sizes.values()):
                        lacking[n] = "it could not be downloaded"
                self.failed.update(lacking)
                ready = [n for n in some if n not in lacking]
                return "" if not ready or len(ready) == len(some) and self.failed.update({n: why for n in some}) is None else self.again(ready)
            return why
        self.failed.update(sort_out(names, attempt))

    def again(self, names):
        self.failed.update(sort_out(names, lambda some: self.pacman(["-S", "--needed", "--", *some])))
        return ""

    def foreign(self, name):
        """One program no repository here has, with what it needs and no repository here has either."""
        plan, group, seen, files = self.plan, [name], {name}, []
        for n in group:
            for x in pac("-T", *plan.theirs[n]["depends"]).stdout.split() if plan.theirs[n]["depends"] else []:
                if pac("-S", "--print", "--print-format", "%n", "--", x).returncode:
                    other = bare(x) if bare(x) in plan.theirs else next((m for m, p in plan.theirs.items() if bare(x) in map(bare, p["provides"])), None)
                    if other and other not in seen:
                        seen.add(other)
                        group.append(other)
        step(f"{name}, {ui.size(sum(plan.theirs[n]['size'] for n in group) or 1)}")

        def build(kept):
            for n in group:
                f = plan.file_of(n) if kept else None
                files.append(f or repack(plan.old, n, f"{WORK}/{n}.pkg.tar"))
            return self.pacman(["-U", "--needed", "--", *files])

        def work():
            kept = any(plan.file_of(n) for n in group)
            why = build(kept)
            if why and kept and not self.unreachable:       # a kept file can be damaged; what is installed was not
                files.clear()
                why = build(False)
            if not why and group[1:]:
                call("pacman", "-D", "--asdeps", *group[1:], check=False)
            return why
        self.unreachable = False
        self.try_(name, work)
        for f in os.listdir(WORK):
            if f.endswith(".pkg.tar"):
                os.unlink(f"{WORK}/{f}")

    def settle(self, package, paths):
        """The person's settings for a program, where the ones here are still as the package brought them."""
        for x in paths:
            if os.path.exists(f"/{x}") and same(f"{self.plan.old}/{x}", f"/{x}"):
                continue
            if untouched(self.here[package], x):
                self.try_(f"/{x}", lambda: self.copy(x, over=True))
            else:
                self.notes.append(f"/{x} differs here and stays")

    def enable(self, name, units):
        for u in units:
            if call("systemctl", "is-enabled", u, check=False).stdout.strip() != "enabled":
                self.try_(name, lambda: "" if call("systemctl", "enable", u, check=False).returncode == 0 else f"it is here, but {u} could not be switched on")

    # -- files

    def copy(self, path, over=False):
        """One file or folder of the other system, in one step, with the owners of the same names."""
        src, dst = f"{self.plan.old}/{path}", f"/{path}"
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        tmp = os.path.join(os.path.dirname(dst), f".{os.path.basename(dst)[:200]}.entropy-adopt")
        scrap(tmp)
        try:
            call("cp", "-a", "--reflink=auto", "-T", "--", src, tmp)
            for d, dirs, files in [("", [], [tmp]), *(os.walk(tmp) if os.path.isdir(tmp) and not os.path.islink(tmp) else ())]:
                for f in [*dirs, *files]:
                    self.own(os.path.join(d, f))
            if not over and os.path.lexists(dst):
                raise Stop(f"{dst} appeared meanwhile, and stays")
            os.rename(tmp, dst)
        finally:
            scrap(tmp)

    def own(self, path):
        """The ids of the other system mean other people here, so go by name; what has no namesake becomes root's."""
        s = os.lstat(path)
        if s.st_uid or s.st_gid:
            uid, gid = self.ids("passwd", s.st_uid), self.ids("group", s.st_gid)
            if (uid, gid) != (s.st_uid, s.st_gid):
                os.lchown(path, uid, gid)
                if not stat.S_ISLNK(s.st_mode):
                    os.chmod(path, stat.S_IMODE(s.st_mode))         # giving a file away drops its set-user bit

    def ids(self, table, number):
        name = next((x[0] for x in rows(f"{self.plan.old}/etc/{table}") if x[2] == str(number)), None)
        return next((int(x[2]) for x in rows(f"/etc/{table}") if x[0] == name), 0) if number else 0

    def copy_all(self, paths):
        done = []
        try:
            for x in paths:
                if not os.path.lexists(f"/{x}"):
                    self.copy(x)
                    done.append(x)
        except (Stop, OSError):
            for x in done:
                scrap(f"/{x}")
            raise

    def service(self, r):
        for x in r["needs"]:
            if x not in self.here:
                return f"it needs {x}, which is not here" if x in self.plan.known else f"it needs {x}, which no repository here has"
        for kind, name in sorted(r["users"]):       # groups first
            self.account(kind, name)
        self.copy_all(r["paths"])
        call("systemctl", "daemon-reload", check=False)
        for u in r["units"]:
            state = call("systemctl", "show", "-p", "LoadState,LoadError", "--", u if "@." not in u else u.replace("@.", "@x."), check=False).stdout
            if "LoadState=loaded" not in state and "LoadState=masked" not in state:
                for x in r["paths"]:
                    scrap(f"/{x}")
                call("systemctl", "daemon-reload", check=False)
                return f"systemd cannot read {ui.clean(u)}, so it was taken out again"
        self.enable(r["name"], r["enable"])
        for path, size_ in r["data"]:
            to, uid = f"/{path}", None
            if not os.path.lexists(to):             # an empty place for it, so that the service can start
                self.empty(path)
            s, t = os.stat(f"{self.plan.old}/{path}"), os.stat(to)
            copy = f"sudo cp -a --reflink=auto {quote(f'{self.plan.shown}/{path}')}/. {quote(to)}/"
            self.notes.append(f"the data of {ui.clean(r['name'])}{', ' + ui.size(size_) if size_ else ''}, stays at {self.plan.shown}/{ui.clean(path)}. To copy it:\n"
                              + copy + (f" && sudo chown -R {t.st_uid}:{t.st_gid} {quote(to)}" if (s.st_uid, s.st_gid) != (t.st_uid, t.st_gid) else ""))

    def empty(self, path):
        s = os.stat(f"{self.plan.old}/{path}")
        os.makedirs(f"/{path}", exist_ok=True)
        os.chown(f"/{path}", self.ids("passwd", s.st_uid), self.ids("group", s.st_gid))
        os.chmod(f"/{path}", stat.S_IMODE(s.st_mode))

    def account(self, kind, name):
        """The user or group a service runs as, with its old number when that is free."""
        import grp
        import pwd
        old, get = self.plan.old, lambda work, x: _or_none(work, x)
        groups = rows(f"{old}/etc/group")
        if kind == "group" or not get(grp.getgrnam, name):
            g = next((x for x in groups if x[0] == name), None)
            if g and not get(grp.getgrnam, name):
                call("groupadd", "-r", *(["-g", g[2]] if not get(grp.getgrgid, int(g[2])) else []), "--", name)
        if kind == "group" or get(pwd.getpwnam, name):
            return
        u = next(x for x in rows(f"{old}/etc/passwd") if x[0] == name)
        main = next((x[0] for x in groups if x[2] == u[3]), name)
        if not get(grp.getgrnam, main):
            self.account("group", main)
        more = [x[0] for x in groups if name in x[3].split(",") and get(grp.getgrnam, x[0])]
        call("useradd", "-r", "-M", "-N", "-g", main, *(["-G", ",".join(more)] if more else []), *(["-u", u[2]] if not get(pwd.getpwuid, int(u[2])) else []),
             "-d", u[5], "-s", u[6] if os.path.exists(u[6]) else "/usr/bin/nologin", "-c", u[4], "--", name)

    # -- the end

    def tell(self, back):
        print()
        came = [r for r in self.on if r["name"] not in self.failed and r["kind"] != "package-settings"]
        for g in self.plan.groups:
            if some := [ui.clean(r["name"]) for r in g["rows"] if r in came]:
                ui.done(f"{g['title'] if g['key'] != 'stays' else 'also'}: {len(some)}")
                ui.dim(ui.cut(", ".join(some), 600))
        for n, why in self.failed.items():
            ui.log("bad", f"{ui.clean(n)}: {why}")
        for x in self.notes:
            first, _, rest = x.partition("\n")
            warn(first)
            if rest:
                ui.dim(rest)
        print()
        if any(r["kind"] == "service" or r.get("enable") or r["kind"] == "files" and r["paths"][0].startswith("etc/") for r in came):
            note("services and settings take effect at the next start")
        if self.failed:
            note("entropy adopt   offers what is missing once more")
        if back:
            note(back)
        return 1 if self.failed else 0


def scrap(path):
    from shutil import rmtree
    if os.path.isdir(path) and not os.path.islink(path):
        rmtree(path, ignore_errors=True)
    elif os.path.lexists(path):
        os.unlink(path)


def quote(path):
    from shlex import quote as q
    return q(path)


def _or_none(work, x):
    try:
        return work(x)
    except KeyError:
        return None


def repack(root, name, to):
    """The installer's own way to make a package again from its installed files. It is one file that has to work alone, so
    the code stays there and is borrowed from there."""
    import importlib.machinery
    import importlib.util
    import pathlib
    import sys
    global _installer
    if not globals().get("_installer"):
        if not os.path.isfile(INSTALLER):
            raise Stop(f"its package file is gone, and {INSTALLER} is not here to make it again", "sudo pacman -S entropy-install")
        written, sys.dont_write_bytecode = sys.dont_write_bytecode, True        # nothing belongs into /usr/bin/__pycache__
        try:
            loader = importlib.machinery.SourceFileLoader("entropyos_install", INSTALLER)
            _installer = importlib.util.module_from_spec(importlib.util.spec_from_loader("entropyos_install", loader))
            loader.exec_module(_installer)
        finally:
            sys.dont_write_bytecode = written
        _installer.log = lambda text: None
    try:
        return str(_installer.repack(pathlib.Path(root), name, pathlib.Path(to)))
    except _installer.Stop as e:
        raise Stop(f"its package could not be made again: {e}")
