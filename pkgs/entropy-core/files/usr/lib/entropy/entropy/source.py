"""Where Entropy's own packages come from. [entropy-updates] has the releases, signed, on GitHub. [entropy], before it in pacman.conf, is a
folder of this computer: what `./forge here` built, and what an update built again for another Qt. pacman takes a package from the first
source that has it, whatever its version, so nothing may stay in the folder that the releases have as new."""
import os
import re
import shutil

from .sysu import run

OWN, RELEASES = "entropy", "entropy-updates"
SOURCES = (OWN, RELEASES)
REPO = "/var/lib/entropy/repo"
KEYRING = "entropy-keyring"              # every list of the releases names it
HERE_ONLY = {"entropy-telegram"}       # what the releases never have (lib/stage-publish.sh)
PACMAN = "/var/lib/pacman"


def listed(path):
    """{package: version} of a source's list."""
    if not os.path.exists(path):
        return {}
    p = run("bsdtar", "-tf", path, check=False)
    return dict(whole(x.split("/")[0]) for x in p.stdout.splitlines() if x.split("/")[0].count("-") >= 2)


def whole(folder):
    """The name and the version out of a folder of pacman's: foot-1.27.0-2"""
    name, version, release = folder.rsplit("-", 2)
    return name, f"{version}-{release}"


def newer(a, b):
    return a != b and int(run("vercmp", a, b).stdout) > 0


def without(path, names):
    """The list at PATH again, without NAMES, {package: version}. It keeps its time, or pacman would not look for a later one."""
    was = os.stat(path)
    new = os.path.realpath(path) + ".new"
    run("bsdtar", "--zstd", "-cf", new, *(x for n, v in names.items() for x in ("--exclude", f"{n}-{v}", "--exclude", f"{n}-{v}/*")), f"@{path}")
    os.utime(new, ns=(was.st_atime_ns, was.st_mtime_ns))
    os.chmod(new, was.st_mode & 0o777)
    os.replace(new, os.path.realpath(path))


def begin():
    """Both lists of our folder, for repo-add: it stops where one is missing."""
    os.makedirs(REPO, exist_ok=True)
    for kind in ("db", "files"):
        path = f"{REPO}/{OWN}.{kind}"
        if not os.path.exists(f"{path}.tar.zst"):
            if os.path.exists(path):
                shutil.copy2(path, f"{path}.tar.zst")
            else:
                run("bsdtar", "--zstd", "-cf", f"{path}.tar.zst", "-T", "/dev/null")


def give_way(sync):
    """In the lists at SYNC, what the releases have as new leaves the list of our folder."""
    theirs, own = listed(f"{sync}/{RELEASES}.db"), f"{sync}/{OWN}.db"
    if old := {n: v for n, v in listed(own).items() if n in theirs and not newer(v, theirs[n])} if theirs else {}:
        without(own, old)


def asked(root=""):
    """Do pacman's settings have the releases?"""
    with open(f"{root}/etc/pacman.conf", errors="replace") as f:
        return bool(re.search(rf"^\s*\[{RELEASES}\]", f.read(), re.M))


def tidy(root=""):
    """The same for the folder itself, and for what is installed: it has done its work there. That goes even before the first list of the
    releases is here, or pacman would find the installed version in the folder and never look further. Without the releases in its settings
    everything stays, because a package that no source has looks like a stranger's."""
    if not asked(root):
        return
    theirs, own = listed(f"{root}{PACMAN}/sync/{RELEASES}.db"), root + REPO
    here = dict(whole(x) for x in os.listdir(f"{root}{PACMAN}/local") if x.count("-") >= 2)
    old = {n: v for n, v in listed(f"{own}/{OWN}.db").items()
           if here.get(n) == v and (n in theirs or not theirs and n not in HERE_ONLY) or n in theirs and not newer(v, theirs[n])}
    if not old:
        return
    for kind in ("db", "files"):
        path = f"{own}/{OWN}.{kind}"
        if os.path.exists(f"{path}.tar.zst"):
            without(f"{path}.tar.zst", old)
            if os.path.exists(path) and not os.path.islink(path):       # the installer leaves a second copy, repo-add a link
                shutil.copy2(f"{path}.tar.zst", path)
    for name in os.listdir(own):
        if name.count("-") >= 3 and ".pkg.tar" in name and old.get(whole(name.rsplit("-", 1)[0])[0]) == whole(name.rsplit("-", 1)[0])[1]:
            os.unlink(f"{own}/{name}")
    if os.path.exists(f"{root}{PACMAN}/sync/{OWN}.db"):
        shutil.copy2(f"{own}/{OWN}.db", f"{root}{PACMAN}/sync/{OWN}.db")
