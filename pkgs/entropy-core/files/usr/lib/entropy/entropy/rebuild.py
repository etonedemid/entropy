"""Programs that belong to one version of Qt only: Quickshell, which draws the desktop, and the Qt theme. Their packages carry
their source in /usr/share/entropy/rebuild. When an update brings another Qt, the copy it is tried on builds them for that one,
and the real system gets both at once."""
import os
import re
import shlex
import shutil
import subprocess

from . import source
from .source import OWN, PACMAN, RELEASES, REPO
from .sysu import read, run

SOURCES = "/usr/share/entropy/rebuild"
MADE = "/var/lib/entropy/update/built"
INSIDE = "/var/lib/entropy/built"       # in the copy
BASE = "qt6-base"


def number(version):
    """6.12.1 out of 6.12.1-2.1"""
    m = re.match(r"(?:\d+:)?(\d+\.\d+\.\d+)", version)
    return m[1] if m else ""


def qt(root=""):
    try:
        return number(os.readlink(f"{root}/usr/lib/libQt6Core.so.6").rpartition(".so.")[2])
    except OSError:
        return ""


def built_for(root=""):
    """{package: the Qt it was built for}"""
    try:
        names = sorted(os.listdir(root + SOURCES))
    except OSError:
        return {}
    return {n: read(f"{root}{SOURCES}/{n}/qt").strip() for n in names if os.path.exists(f"{root}{SOURCES}/{n}/PKGBUILD")}


def stale(root=""):
    """The packages of the system in ROOT that were built for another Qt than it has."""
    there = qt(root)
    return [n for n, v in built_for(root).items() if there and v != there]


def released_for(name, where):
    """The Qt that the release of a package was built for. It says so in what it provides, for it is not downloaded yet."""
    m = re.search(rf"^Provides *: .*\b{re.escape(name)}-qt=(\S+)", run("pacman", "-Si", "--dbpath", where, f"{RELEASES}/{name}", check=False).stdout, re.M)
    return m[1] if m else ""


def after(new, where=PACMAN):
    """The packages that will have to be built once NEW (update.new_packages) is in. WHERE: the lists it was found in."""
    comes = {n[0]: n for n in new}
    then = number(comes[BASE][2]) if BASE in comes else qt()
    if not then:
        return []
    def of(name, now):                  # a newer one that comes along may be for that Qt already
        file = comes[name][5] if name in comes else ""
        if not file:                    # it stays, or it is one of due()'s own lines
            return now
        if comes[name][3] == RELEASES:
            return released_for(name, where) or then
        p = run("bsdtar", "-xOf", f"{REPO}/{file}", f"{SOURCES[1:]}/{name}/qt", check=False)
        return p.stdout.strip() if p.returncode == 0 else then
    return [n for n, now in built_for().items() if of(n, now) != then]


def following(version):
    """The version of a package that is built once more: 1.0-3 -> 1.0-3.1 -> 1.0-3.2"""
    ver, _, rel = version.rpartition("-")
    whole, _, part = rel.partition(".")
    return f"{ver}-{whole}.{int(part or 0) + 1}"


def due(new, have, where):
    """after(NEW) as lines for the list of what is new, but for those that are in it."""
    names = {n[0] for n in new}
    return [(n, have[n], following(have[n]), OWN, 0, "") for n in after(new, where) if n not in names and n in have]


def tools(names):
    """What it takes to build them: their own needs, and a compiler."""
    found = {"base-devel"}
    for n in names:
        p = subprocess.run(["bash", "-c", 'source "$1" && printf "%s\\n" "${makedepends[@]}"', "bash", f"{SOURCES}/{n}/PKGBUILD"], stdin=subprocess.DEVNULL, capture_output=True, text=True)
        found.update(p.stdout.split())
    return sorted(found)


def missing(names):
    """Those of NAMES that this system does not have."""
    return run("pacman", "-T", *names, check=False).stdout.split()


# Runs as root in the copy, which has no network: all it needs was downloaded. The compiler runs as nobody, in a /tmp that goes with it,
# steps aside for everything else, and is the first to go when the memory runs out: the update itself is the last.
BUILD = """
set -e; export LC_ALL=C.UTF-8
mapfile -t gone < <(pacman -T "${tools[@]}")
(( ! ${#gone[@]} )) || pacman "${less[@]}" -S --needed --noconfirm --asdeps "${gone[@]}"
rm -rf "$out"; mkdir -p "$out"
jobs=$(( $(sed -n 's/^MemAvailable: *\\([0-9]*\\) kB/\\1/p' /proc/meminfo) / 1048576 )); (( jobs <= $(nproc) )) || jobs=$(nproc); (( jobs > 0 )) || jobs=1
for p in "$@"; do
  at=/tmp/build/$p; mkdir -p /tmp/build /tmp/home; cp -r "$from/$p" "$at"
  now=$(LC_ALL=C pacman -Q "$p"); rel=${now##*-}; part=0; [[ $rel != *.* ]] || part=${rel#*.}
  sed -i "s/^pkgrel=.*/pkgrel=${rel%%.*}.$((part + 1))/" "$at/PKGBUILD"
  chown -R nobody: "$at" /tmp/home; chmod 755 /tmp/build; cd "$at"
  (echo 800 >/proc/self/oom_score_adj; exec setpriv --reuid nobody --regid nobody --clear-groups nice -n 15 env HOME=/tmp/home USER=nobody LOGNAME=nobody SRCDEST="$at" PKGDEST="$at" BUILDDIR="$at" PACKAGER="this computer" PKGEXT=.pkg.tar.zst \\
    CMAKE_BUILD_PARALLEL_LEVEL="$jobs" MAKEFLAGS="-j$jobs" makepkg -f --nodeps --noconfirm)
  install -m644 -t "$out" "$at/$p"-[0-9]*.pkg.tar.zst
  rm -rf "$at"
done
pacman "${less[@]}" -U --noconfirm "$out"/*.pkg.tar.zst
"""


def build(inside, root, names, needs, binds, log, less=()):
    """Build NAMES in the copy at ROOT and put them in there. LESS: what pacman gets while the releases are left out. Returns what is wrong, or None; the packages lie in MADE."""
    head = f"tools=({shlex.join(needs)}); less=({shlex.join(less)}); from={SOURCES}; out={INSIDE}\n"
    shutil.rmtree(MADE, ignore_errors=True)
    p = inside(root, ["bash", "-c", head + BUILD, "bash", *names], binds, stdin=subprocess.DEVNULL, stdout=log, stderr=log)
    log.flush()
    if p.returncode or stale(root):
        return f"{' and '.join(names)} could not be built for Qt {qt(root)}"
    shutil.copytree(root + INSIDE, MADE)
    return None


def offer(sync):
    """What was built goes into our own source of packages, and pacman's list of it in SYNC follows. Returns the names."""
    files = sorted(f"{MADE}/{f}" for f in os.listdir(MADE)) if os.path.isdir(MADE) else []
    if not files:
        return []
    source.begin()
    there = [shutil.copy(f, REPO) for f in files]
    run("repo-add", "--quiet", "--remove", f"{REPO}/{OWN}.db.tar.zst", *there)
    shutil.copyfile(f"{REPO}/{OWN}.db.tar.zst", f"{sync}/{OWN}.db")
    shutil.rmtree(MADE, ignore_errors=True)
    return [os.path.basename(f).rsplit("-", 3)[0] for f in there]
