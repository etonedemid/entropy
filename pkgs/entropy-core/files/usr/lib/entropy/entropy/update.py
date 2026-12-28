"""entropy update: the whole system in one command, tried on a copy first."""
import contextlib
import json
import os
import re
import shlex
import signal
import stat
import subprocess
import sys
import time

from . import points, rebuild, source, ui
from .report import PACMAN_LOG, PERSONS, ROOT, ROOTS, STOP, WINDOW, Download, Packages, Report, persons, refuse, since, size
from .sysu import ENTROPY, as_root, busy_lock, have, loud, patient, person, read, read_json, tool, write
from .sysu import run as call
from .ui import Stop, c, note, step, warn

USAGE = """entropy update
update everything. It marks a checkpoint, downloads, runs the upgrade on a copy of the system and checks the result
there. Only when all is well does it touch the real one. If a check fails, nothing changes.

      --check             only list what is new
      --no-rehearsal      upgrade at once, without trying it on a copy
  -y, --yes               do not ask
      --json              with --check: print JSON for programs
  -h, --help              this text

pacman -Syu works too: it makes a checkpoint first, but rehearses nothing.
Your own scripts in ~/.config/entropy/hooks/post-update.d run after an update.
"""
STATE = "/var/lib/entropy/update"
LOG = "/var/log/entropy-update.log"
IMAGES = f"{STATE}/images"              # there while the start-up images have to follow an upgrade
INSTALL = f"{STATE}/install"            # there while one goes in: its packages, and how it was before (unfinished)
LAST = f"{STATE}/run.json"              # the report of the last one that ended well, for a login after a restart
LOCAL = "/var/lib/pacman/local"
SYNC = "/var/lib/pacman/sync"
# What only a restart replaces, and what a new login does.
RESTART = re.compile(r"linux(-(cachyos|lts|zen|firmware).*)?|.*nvidia.*|systemd(-libs)?|glibc|.*-ucode|dbus(-broker.*)?|mesa|btrfs-progs|cryptsetup")
IMAGE = re.compile(r"linux(-(cachyos|lts|zen).*)?|.*nvidia.*|systemd.*|.*-ucode|mkinitcpio.*|btrfs-progs|kmod|entropy-boot|sbctl")
LOGIN = re.compile(r"hyprland|aquamarine|quickshell|uwsm|pipewire|wireplumber|qt6-(base|declarative|wayland)|entropy-(desktop|shell|session|windows|quickshell)")


def run(args):
    opts, rest = ui.options(USAGE, args)
    if WINDOW:
        sys.stdout.reconfigure(line_buffering=True)
    if rest and WINDOW and rest[0] in ("look", "finish", "again"):     # the updater's own words, with nobody to ask
        return {"look": look, "finish": finish_alone, "again": finish_alone}[rest[0]](*rest[1:])
    if rest and rest != ["as-root"]:
        raise Stop(f"entropy update takes no '{rest[0]}'", "it updates everything: a part of a rolling system on its own breaks", 2)
    if opts.get("check"):
        return check(opts)
    if rest:
        return upgrade(opts)
    if os.geteuid() == 0:
        raise Stop("run this as yourself, not as root", "it asks for the password when it needs it, and what follows the packages belongs to you")
    settled()                                       # before the password is asked for
    started = time.time()
    keep = Awake()
    try:
        with Report(persons("person.json"), PERSONS, run_of="", trouble=[]) as told:
            shown()
            code = as_root(["update", "as-root", *(f"--{k}" for k in ("yes", "no-rehearsal") if opts.get(k))])
            last = read_json(f"{STATE}/last.json", {})
            if code or last.get("time", 0) < started - 1:
                told.end("stopped")                 # root's part has said why
                return code
            told.tell(run_of=read_json(ROOT, {}).get("run", ""))
            after(opts, last, told)
            finished(told.data["run_of"])
    finally:
        keep.stop()
    return finish(last)


def shown():
    """The updater's window shows this one too."""
    if have("systemctl") and persons():
        subprocess.run([tool("systemctl"), "--user", "--quiet", "--no-block", "start", "entropy-updater.service"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


class Hold:
    """No sleep and the like while an upgrade is in the middle."""
    def __init__(self, what):
        self.held = subprocess.Popen(inhibitor(what), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                     start_new_session=True) if have("systemd-inhibit") else None

    def __enter__(self):
        return self

    def __exit__(self, *_):
        if self.held:
            with contextlib.suppress(OSError):
                os.killpg(self.held.pid, signal.SIGTERM)    # systemd-inhibit and what it waits for
            self.held.wait()


def inhibitor(what):
    """The words that hold WHAT off for as long as this very process lives, however it ends."""
    return [tool("systemd-inhibit"), f"--what={what}", "--who=entropy update", "--why=An update is running", "--mode=block", "tail", f"--pid={os.getpid()}", "-f", "/dev/null"]


class Awake:
    """Keep sudo's memory fresh and the computer awake while this runs."""
    def __init__(self, sudo=True):
        from threading import Event, Thread
        self.over = Event()
        self.hold = subprocess.Popen(inhibitor("idle:sleep"), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) if have("systemd-inhibit") else None
        if sudo:
            Thread(target=self.beat, daemon=True).start()

    def beat(self):
        while not self.over.wait(60):
            subprocess.run([tool("sudo"), "-n", "true"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def stop(self):
        self.over.set()
        if self.hold:
            self.hold.terminate()


# ---- what is new ---------------------------------------------------------------------------------------------

LESS = []           # what every call of pacman gets while Entropy's releases are left out: settings without them
WHY = []            # and the reason


def private_db(where):
    """A database folder of our own: the real list of installed packages, and a place for fresh lists of what exists."""
    os.makedirs(f"{where}/sync", exist_ok=True)
    if not os.path.islink(f"{where}/local"):
        os.symlink("/var/lib/pacman/local", f"{where}/local")
    from shutil import copy2
    for n in os.listdir(SYNC) if os.path.isdir(SYNC) else []:
        if n.endswith((".db", ".db.sig")) and not os.path.exists(f"{where}/sync/{n}"):
            copy2(f"{SYNC}/{n}", f"{where}/sync/{n}")
    return where


def refresh(where):
    """Fresh lists in the database at WHERE. When Entropy's releases are no good, LESS has settings without them."""
    lock = f"{where}/db.lck"
    if os.path.exists(lock):
        os.unlink(lock)                             # ours alone, and we hold our own lock
    root = os.geteuid() == 0
    cmd = [] if root else [tool("fakeroot"), "--"]
    def fetch(*more):
        return subprocess.run([*cmd, tool("pacman"), "-Sy", "--dbpath", where, "--logfile", "/dev/null", *([] if root else ["--disable-sandbox"]), *more],
                              stdin=subprocess.DEVNULL, capture_output=True, text=True, env={**os.environ, "LC_ALL": "C.UTF-8"})
    p, passed, waited, config, ours = fetch(), {}, 0, [], f"{where}/sync/{source.RELEASES}.db"
    # A mirror in the middle of its own update has the new list with the old signature. pacman stops there; the next mirror is asked instead.
    # Entropy's releases have one place only, where a new one can come between the list and its signature: that one is asked again.
    while p.returncode or (not LESS and os.path.exists(ours) and source.KEYRING not in source.listed(ours)):       # or another file of ours as the list
        bad = set(re.findall(r"^error: (\S+): signature from .* is invalid$", p.stderr, re.M))
        if bad == {source.RELEASES} and waited < 3:
            waited += 1
            time.sleep(waited)
        elif bad - {source.RELEASES} and len(passed) < 40 and (settings := other_mirrors(call("pacman-conf", *LESS, check=False).stdout, bad - {source.RELEASES}, passed)):
            write(f"{where}/pacman.conf", settings)
            config = ["--config", f"{where}/pacman.conf"]
        elif leave_out(where, p.stderr, *config):
            config = LESS
        else:
            break
        for name in bad - {source.RELEASES} if LESS else bad:
            for end in ("db", "db.sig"):
                with contextlib.suppress(FileNotFoundError):
                    os.unlink(f"{where}/sync/{name}.{end}")
        p = fetch(*config)
    if p.returncode:
        words = [x for x in p.stderr.split("\n") if x.startswith("error:")]
        s = os.statvfs(where)
        hint = "the disk is full: free some space, then try again" if s.f_bavail * s.f_frsize < 1 << 30 else "check the network, then try again"
        raise Stop(f"could not get the package lists: {words[-1][7:] if words else 'pacman gave no reason'}", hint)
    source.give_way(f"{where}/sync")


def leave_out(where, said, *config):
    """From here on without Entropy's releases, if that is not so yet and pacman's settings have them: True. One source that is no good keeps
    pacman from all the others, and this one is a single place that can be down, cut short, or in wrong hands. What the system has of its list
    stays, since plain pacman wants one."""
    if LESS or not (settings := without_releases(call("pacman-conf", *config, check=False).stdout)):
        return False
    for end in ("db", "db.sig"):
        with contextlib.suppress(FileNotFoundError):
            os.unlink(f"{where}/sync/{source.RELEASES}.{end}")
    private_db(where)
    write(f"{where}/without.conf", settings)
    LESS[:] = ["--config", f"{where}/without.conf"]
    if m := re.search(rf"^error: {source.RELEASES}: key \"(\w+)\" is unknown", said, re.M):
        WHY[:] = [f"Entropy's releases are signed with the key {m[1][-16:]}, which this computer does not know, so its own packages stay as they are for now. "
                  "/usr/share/doc/entropy-keyring/new-key.txt has the way on"]
    elif re.search(rf"^error: failed retrieving file '{source.RELEASES}", said, re.M):
        WHY[:] = ["Entropy's releases did not answer, so its own packages stay as they are for now"]
    else:
        WHY[:] = ["Entropy's releases are broken, so its own packages stay as they are for now"]
    return True


def without_releases(settings):
    """SETTINGS, as pacman-conf prints them, without Entropy's releases. Empty when they are not in there."""
    parts = re.split(r"^(?=\[)", settings, flags=re.M)
    rest = [x for x in parts if not x.startswith(f"[{source.RELEASES}]")]
    return "".join(rest) if len(rest) < len(parts) else ""


def other_mirrors(settings, bad, passed):
    """SETTINGS, as pacman-conf prints them, without the mirrors that gave the repositories in BAD a wrong list. PASSED, {(repository,
    mirror)}, remembers them. Empty when one of the repositories has no mirror left."""
    out, repo, left = [], "", {}
    for line in settings.splitlines():
        if m := re.fullmatch(r"\[(.+)\]", line):
            repo = m[1]
        elif line.startswith("Server = "):
            server = line.removeprefix("Server = ")
            if repo in bad and repo not in left and (repo, server) not in passed:       # the one that was asked just now
                left[repo] = 0
                passed[repo, server] = True
            if (repo, server) in passed:
                continue
            left[repo] = left.get(repo, 0) + 1
        out.append(line)
    return "\n".join(out) + "\n" if all(left.get(r) for r in bad) else ""


def installed(names=()):
    p = call("pacman", "-Q", *names, check=False)
    return dict(line.split(" ", 1) for line in p.stdout.splitlines() if " " in line)


def or_without(where, what):
    """What WHAT() returns. When that stops: once more without Entropy's releases, and when that stops, too, it was not them."""
    try:
        return what()
    except Stop as first:
        if not leave_out(where, ""):
            raise
        try:
            return what()
        except Stop:
            raise first


def new_packages(where, again=()):
    """[(name, installed version or "", new version, repository, bytes to download, name of its file)]"""
    p = call("pacman", *LESS, "-Su", "--dbpath", where, "--print", "--print-format", "%n %v %r %s %f", *again, check=False)
    if p.returncode:
        words = [x.removeprefix(":: ") for x in (p.stderr + p.stdout).split("\n") if x.startswith("error:") or x.startswith(":: ")]
        if "could not satisfy dependencies" in p.stderr:
            raise Stop(f"the repositories are between two states: {ui.cut(' '.join(words[1:2]) or 'some packages do not fit together', 300)}",
                       "nothing changed. Try again in a few hours; if it stays, ask pacman: sudo pacman -Syu")
        raise Stop("pacman cannot work out the upgrade: " + (" ".join(words[:3]).replace("error: ", "") or "it gave no reason"),
                   "if it is a question for you, ask it directly: sudo pacman -Syu")
    have_ = installed()
    found = [x.split(" ") for x in p.stdout.splitlines() if x.count(" ") == 4]
    new = [(n, have_.get(n, ""), v, r, int(s), f) for n, v, r, s, f in found if have_.get(n) != v or n in again]
    return new + rebuild.due(new, have_, where)


def group(name, repository):
    """What it needs to come into use, or that it is Entropy's own."""
    return "entropy" if repository in source.SOURCES else "restart" if RESTART.fullmatch(name) else "login" if LOGIN.fullmatch(name) else "program"


def listed(new):
    return {"packages": [{"name": n, "from": a, "to": b, "repository": r, "bytes": s, "group": group(n, r)} for n, a, b, r, s, _ in new], "bytes": sum(n[4] for n in new)}


def show_new(new):
    if not new:
        return
    big = lambda n: 0 if RESTART.fullmatch(n[0]) or LOGIN.fullmatch(n[0]) else 1
    new = sorted(new, key=lambda n: (big(n), n[0]))
    most = 30
    ui.head("new packages")
    ui.table([[c("pale" if not big(n) else "dim", n[0]), c("dim", ui.cut(n[1] or "new", 28)), ui.cut(n[2], 28), c("dim", n[3])] for n in new[:most]], indent=ui.PAD)
    if len(new) > most:
        note(f"and {len(new) - most} more")
    print(f"{ui.count(len(new), 'package')}, {ui.size(sum(n[4] for n in new))} to download")


def about(text):
    """What pacman and yay say about programs: {name: {label: value}}. One that comes twice stays empty: a description with lines of
    its own could speak for another program."""
    found, one = {}, {}
    for line in re.sub(r"\033\[[0-9;]*m", "", text).splitlines():
        label, colon, value = line.partition(" : ")
        if not colon or label.startswith(" "):
            continue
        if label.strip() == "Name":
            twice = value.strip() in found
            found[value.strip()] = one = {}
            if twice:
                one = {}
        one[label.strip()] = value.strip()
    return found


def same(here, there):
    """Whether two programs of one name are the same one: they share their website or their description. What says nothing
    does not count: a field that is empty, the front page of a place that has everybody's programs, a word or the name alone."""
    site = lambda p: re.sub(r"^https?://(www\.)?|(\.git)?/*$", "", p.get("URL", "").lower())
    words = lambda p: " ".join(p.get("Description", "").lower().split())
    shared = lambda of, empty: of(here) == of(there) and not re.fullmatch(empty, of(here))
    return bool(here and there) and (shared(site, r"(none|aur\.archlinux\.org|(github|gitlab|codeberg|bitbucket|sourceforge)\.\w+)?") or shared(words, r"\S*"))


def aur():
    """What is newer in the AUR, when a helper is there to ask: (the programs, those of them that are somebody else's, all names yay has to
    leave alone, those it may replace). yay goes by the name alone, and would put a stranger's program over one that was built here."""
    if not have("yay"):
        return [], [], [], []
    p = call("yay", "-Qua", check=False, timeout=30)
    new = [(x[0], x[1], x[3]) for x in (line.split() for line in re.sub(r"\033\[[0-9;]*m", "", p.stdout).splitlines()) if len(x) >= 4 and x[2] == "->"]
    if not new:
        return [], [], [], []
    names = sorted({n for n, _, _ in new} | set(call("pacman", "-Qmq", check=False).stdout.split()))
    here = about(call("pacman", "-Qi", *names, check=False).stdout)
    there = about(call("yay", "-Si", "--aur", *names, check=False, timeout=60).stdout)
    # One that the AUR said nothing about waits for the next look: nothing shows whose it is.
    ours = [n for n in names if same(here.get(n), there.get(n))]
    skip = [n for n in names if n not in ours and (n in there or any(n == x[0] for x in new))]
    return [x for x in new if x[0] in ours], [x[0] for x in new if x[0] in skip and x[0] in there], skip, ours


def show_others(others):
    if others:
        note(f"left alone: {', '.join(others)}. The AUR has another program of that name.")


def what_is_new():
    """(a database with fresh lists, whether Entropy's releases did not answer, what is new in the repositories, what is new in the AUR,
    what only has the name of something there)"""
    where = STATE + "/db" if os.geteuid() == 0 else os.path.join(os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "entropy/pacman")
    lock = busy_lock("update-check")
    if not lock:
        raise Stop("another check is running", "try again in a moment")
    private_db(where)
    refresh(where)
    new = or_without(where, lambda: new_packages(where))
    return where, bool(LESS), new, *aur()[:2]


def look():
    """What is new, for the updater: into a file it reads when this ended."""
    from .report import plain
    found = {"error": None}
    try:
        _, unreached, new, other, others = what_is_new()
        found |= listed(new) | {"unreached": unreached, "aur": [{"name": n, "from": a, "to": b} for n, a, b in other], "others": others[:20]}
    except Stop as e:
        found["error"] = dict(zip(("text", "hint"), plain(e)))
    write(persons("found.json"), json.dumps(found))
    return 1 if found["error"] else 0


def check(opts):
    _, unreached, new, other, others = what_is_new()
    if opts.get("json"):
        return ui.out_json({"packages": [{"name": n, "from": a, "to": b, "repository": r, "bytes": s} for n, a, b, r, s, _ in new],
                            "aur": [{"name": n, "from": a, "to": b} for n, a, b in other], "others": others, "unreached": unreached, "restart": sorted(n[0] for n in new if RESTART.fullmatch(n[0]))})
    if unreached:
        warn(WHY[0])
    show_new(new)
    if other:
        print(f"from the AUR: {', '.join(n for n, _, _ in other)}")
    show_others(others)
    if not new and not other:
        print("everything is up to date.")
    elif new:
        print(c("dim", "entropy update   installs them"))


# ---- the upgrade, as root --------------------------------------------------------------------------------------

def settled():
    """An upgrade belongs to the system that will start again, so not while that is another one than this."""
    from . import systemback
    if systemback.rewound():
        raise Stop("this is the copy that Entropy Rewind started, and what is updated here goes with it",
                   "entropy reverse system   makes it the usual one; restart, then update")
    if systemback.pending():
        raise Stop("the next start uses an older system, so an update now would be left behind", "restart first, or  entropy reverse undo  keeps this one")


def held_open(path):
    """Has any program this file open? Root sees all of them."""
    with contextlib.suppress(OSError):
        want = os.stat(path)
        for pid in filter(str.isdigit, os.listdir("/proc")):
            with contextlib.suppress(OSError):
                for fd in os.listdir(f"/proc/{pid}/fd"):
                    with contextlib.suppress(OSError):
                        if os.path.samestat(os.stat(f"/proc/{pid}/fd/{fd}"), want):
                            return True
    return False


def unlocked():
    """pacman holds its lock open for as long as it works. One that nobody holds is left over from a power cut or a kill."""
    settled()
    lock = "/var/lib/pacman/db.lck"
    if not os.path.exists(lock):
        return
    if held_open(lock) or call("pgrep", "-x", "pacman|yay|paru|pamac.*", check=False).returncode == 0:
        raise Stop("another program is installing packages", "wait until it is done")
    os.unlink(lock)
    note("pacman's lock was left behind by one that is gone")


def free_for_us():
    unlocked()
    s = os.statvfs("/")
    if s.f_bavail * s.f_frsize < 6 << 30:
        raise Stop(f"only {ui.size(s.f_bavail * s.f_frsize)} are free, and an update needs 6 GB", "sudo pacman -Sc   and   entropy reverse prune   free some")


def esp():
    """True when the EFI partition is there. Looking into the folder wakes an automount; what counts is what follows."""
    try:
        os.listdir("/efi")
    except OSError:
        pass
    there = lambda: any(x.split(" ")[1:3] == ["/efi", "vfat"] for x in read("/proc/self/mounts").splitlines())
    return tool("entropy-uki") != "entropy-uki" or there() or (call("mount", "/efi", check=False).returncode == 0 and there())


def pacnew():
    found = []
    for d, dirs, files in os.walk("/etc"):
        found += [os.path.join(d, f) for f in files if f.endswith(".pacnew")]
    return sorted(found)


def pacman_real(args, critical=False, env_more=None, **kw):
    """pacman on the running system. In a scope of its own, because an upgrade of systemd restarts the user's manager
    and would take a pacman inside the desktop session down with it. A CRITICAL one is out of the terminal's reach. The
    window's update is a system unit already, which a shutdown waits for; it would not wait for such a scope."""
    scope = ["systemd-run", "--scope", "--quiet", "--collect"] if os.path.isdir("/run/systemd/system") and not WINDOW else []
    code, stopped = patient([*scope, tool("pacman"), *LESS, *args], env={**os.environ, "ENTROPY_UPDATE_PACMAN": "1", "ENTROPY_UPDATE": "1", **(env_more or {})},
                            stdin=subprocess.DEVNULL, start_new_session=critical, **kw)
    if stopped:
        raise KeyboardInterrupt
    return code


def installed_stamp():
    """Changes whenever any package does."""
    return "\n".join(sorted(os.listdir("/var/lib/pacman/local")))


def lists_back(old, stamp):
    """Put pacman's own lists of what exists back as they were, unless packages changed meanwhile: then the new ones
    are the ones that fit. Moving a folder needs no space, so this works on a full disk."""
    from shutil import rmtree
    if not os.path.isdir(old):
        return
    if installed_stamp() == read(stamp):
        rmtree(SYNC, ignore_errors=True)
        os.rename(old, SYNC)
    else:
        rmtree(old, ignore_errors=True)


def stop(text, hint, seen_hint, seen_text=None, code=1):
    """An error whose words count on a terminal, and what the window says instead."""
    e = Stop(text, hint, code)
    e.seen = seen_text, seen_hint
    return e


def upgrade(opts):
    if os.geteuid() != 0:
        raise Stop("this part needs root", "entropy update")
    lock = busy_lock("update")
    if not lock:
        busy = Stop("another update, or going back with the system, is running", "wait until it is done")
        if WINDOW:
            refuse(busy)
        raise busy
    if WINDOW:                                      # all we say goes to the log, which begins anew
        with contextlib.suppress(OSError):
            os.truncate(LOG, 0)
    with Report(ROOT, ROOTS, STOP, person().pw_uid, packages=[], bytes=0, checkpoint="", after=None, last=LAST) as told, \
            ui.stoppable() if WINDOW else contextlib.nullcontext(), Hold("idle:sleep:handle-lid-switch") if WINDOW else contextlib.nullcontext():
        told.step("look")
        free_for_us()
        old, stamp = f"{SYNC}.before", f"{STATE}/packages-before"
        lists_back(old, stamp)                      # an update that the power cut short left them aside
        done, waiting = [], {}
        try:
            code = try_and_upgrade(opts, old, stamp, done, told, waiting)
            if code:
                told.end("stopped")                 # the answer was no
            else:
                told.end("done")
                # Only now: until its report is on the disk, the note says what is missing. What still waits is for the next one.
                note_down(waiting) if waiting else through()
            return code
        except KeyboardInterrupt:
            raise stop("stopped. " + ("The upgrade itself is done" if done else "Nothing was upgraded"),
                       "entropy update   starts over; what was downloaded is kept", "what was downloaded is kept", code=130)


# ---- an upgrade that was cut off -------------------------------------------------------------------------------

def unfinished():
    """How far the last upgrade got, if it did not get to its end: {"names", "checkpoint" and "pacnew" from before it, "log": where
    pacman's log was, "boot", "in": all packages are in and on the disk, "run": which one it was}. "later": what an earlier one still owes (mend).
    Else {}."""
    cut = read_json(INSTALL, {})
    if not cut.get("in"):
        return cut
    if cut.get("run", "") == read_json(LAST, {}).get("run"):
        return {"later": cut["later"]} if cut.get("later") else {}      # it did get there, and only the note came back with the power
    return cut if cut.get("boot") == boot() or os.path.exists(IMAGES) else {**cut, "names": []}      # that restart has happened


def note_down(cut, **more):
    write(INSTALL, json.dumps({**cut, **more}), sure=True)


def through():
    with contextlib.suppress(FileNotFoundError):
        os.unlink(INSTALL)
    with contextlib.suppress(OSError):
        fd = os.open(STATE, os.O_RDONLY | os.O_DIRECTORY)
        os.fsync(fd)
        os.close(fd)


def mend(cut, where):
    """(CUT, what goes in again, what has to wait until its source is good again), the last two as {name: how it was left}. A pacman that was killed inside a package
    leaves an entry without a description: it says that the new version is there, and the next pacman does nothing about it. After a power cut
    whatever came in last may be empty files, so then all of that upgrade goes in once more, and a keyring always does: its keys may not be with
    pacman yet. No package goes in again as an older one: a list from before the upgrade would take its repairs back. Both go from note to note
    until they are in."""
    p = call("pacman", *LESS, "-Sl", "--dbpath", where, check=False)
    if p.returncode and leave_out(where, p.stderr):
        return mend(cut, where)
    known = {}
    for _, n, v, *_ in (x.split(" ") for x in p.stdout.splitlines() if x.count(" ") >= 2):
        known.setdefault(n, v)
    good = lambda name, version: name in known and (known[name] == version or not source.newer(version, known[name]))
    if cut.get("names") and "began" not in cut:
        cut["began"] = os.path.getmtime(INSTALL)
    half = {f"{n}-{v}": n for n, v in map(source.whole, half_entries()) if good(n, v)}
    if half:                                        # first the note, then the entries: else nothing would know of them
        cut = {"checkpoint": "", "pacnew": pacnew(), "log": size(PACMAN_LOG), "boot": boot(), "began": time.time(), **cut, "in": False, "names": sorted({*cut.get("names", []), *half.values()})}
        note_down(cut)
        for d in half:
            rmtree_quietly(f"{LOCAL}/{d}")
    there, owed = installed(), {}
    removed = lambda log: set(re.findall(r"\[ALPM\] removed (\S+) \(", since(PACMAN_LOG, log)))      # by hand, since then
    for n, how in cut.get("later", {}).items():
        if there.get(n, "") == how["version"] and n not in removed(how["log"]):
            owed[n] = how
    if not cut.get("in"):
        log, dark = cut.get("log", 0), cut.get("boot") != boot()
        gone, how = removed(log), {"log": log, **({"began": cut.get("began", 0), "until": started()} if dark else {})}
        owed.update({n: {**how, "version": there.get(n, "")} for n in cut.get("names", []) if n not in gone and (dark or n not in there or has_keys(n, there[n]))})
    again = {n: owed[n] for n in sorted(owed) if n in known and (n not in there or good(n, there[n]))}
    for n in again:
        if "until" in owed[n]:
            emptied(n, there.get(n, ""), owed[n]["began"], owed[n]["until"])
    return cut, again, {n: how for n, how in owed.items() if n not in again and (n in known or LESS)}


def has_keys(name, version):
    """Does it bring keys for pacman? gnome-keyring ends that way, too."""
    files = read(f"{LOCAL}/{name}-{version}/files")
    return name.endswith("-keyring") and (not files or "usr/share/pacman/keyrings/" in files)


def half_entries():
    return [d for d in os.listdir(LOCAL) if d.count("-") > 1 and not size(f"{LOCAL}/{d}/desc")]


def emptied(name, version, began, until):
    """A setting that the power left empty between BEGAN and UNTIL goes: pacman would take it for the owner's own and leave it."""
    for path, sum_ in re.findall(r"^(etc/\S.*)\t([0-9a-f]{32})$", read(f"{LOCAL}/{name}-{version}/files"), re.M):
        with contextlib.suppress(OSError):
            what = os.lstat("/" + path)
            if stat.S_ISREG(what.st_mode) and not what.st_size and began <= what.st_ctime <= until and sum_ != "d41d8cd98f00b204e9800998ecf8427e":
                os.unlink("/" + path)


def started():
    """When this start of the computer began."""
    return int(re.search(r"^btime (\d+)", read("/proc/stat"), re.M)[1])


def boot():
    return read("/proc/sys/kernel/random/boot_id").strip()


def why_not(start):
    """What pacman wrote last into the log, from START on, as (what happened, what to do) for the window."""
    said = since(LOG, start)
    if m := re.search(r"^(\S+: /.+ exists in filesystem.*)", said, re.M):
        return m[1], "try again in a day or two, when these packages fit together" if "(owned by" in m[1] else "move that file away, then try again"
    if "not enough free disk space" in said or "No space left" in said:
        return "the disk is too full", "sudo pacman -Sc and entropy reverse prune free some"
    m = re.search(r"^error: (.+)", said, re.M)
    return m[1] if m else "pacman gave no reason", "the log says more; then try again"


def not_done(start):
    """Steps of packages that failed. pacman goes on after them and calls the upgrade a success."""
    found, last = [], ""
    for line in since(LOG, start).splitlines():
        if line.startswith("error: command failed to execute correctly") and last:
            found.append(last)
        elif m := re.match(r"\(\s*\d+/\d+\) (.+?)(\.\.\.)?$", line) or re.match(r"(?:upgrading|installing|reinstalling) (\S+?)\.\.\.", line):
            last = m[1]
    return list(dict.fromkeys(found))


def follow_with_images(new, began, back, told):
    """The boot package's own hook has built the start-up images when it could; a failure in a hook does not stop pacman, so look."""
    image = "/efi/EFI/entropyos/entropyos.efi"
    told.step("images")
    if not (os.path.exists(image) and os.path.getmtime(image) >= began - 2):
        with ui.unbroken(LOG):
            step("building and signing the start-up images")
            code, _ = patient([tool("entropy-uki"), "build"], start_new_session=True)
        if code:
            raise stop("the start-up images did not build. Do not restart before they do", f"sudo entropy-uki build   tries again\n{back}", "try again builds them once more")
    with contextlib.suppress(FileNotFoundError):
        os.unlink(IMAGES)


def try_and_upgrade(opts, old, stamp, done, told, waiting):
    from shutil import copytree
    where = private_db(STATE + "/db")
    step("looking for what is new")
    refresh(where)
    cut, again, later = unfinished(), {}, {}

    def look():
        nonlocal cut, again, later
        cut, again, later = mend(cut, where)
        return new_packages(where, again)

    new = or_without(where, look)
    if LESS:
        warn(WHY[0])
    still = lambda: later and warn(f"the last upgrade was cut off, and {', '.join(later)} cannot go in again yet. The next update tries it once more")
    still()
    told.tell(**listed(new))
    if not new:
        told.skip(*ROOTS[1:])
        told.tell(checkpoint=cut.get("checkpoint", ""))
        if os.path.exists(IMAGES) and have("entropy-uki") and esp():        # the last update got no further than this
            told.no_stop()
            follow_with_images(new, time.time(), "it has no checkpoint to go back to", told)
        print("everything from the repositories is up to date.")
        if later:
            waiting["later"] = later
        return ended(cut, [], told)
    show_new(new)
    if any(IMAGE.fullmatch(n[0]) for n in new) and have("entropy-uki") and not esp():
        raise Stop("/efi is not mounted, so the start-up images could not follow the upgrade", "sudo mount /efi   then   entropy update")
    build = rebuild.after(new, where)               # for another Qt; the copy does it
    if build and opts.get("no-rehearsal") and not WINDOW:
        new = [n for n in new if n[5]]
        warn(f"{' and '.join(build)} would have to be built for the new Qt, which only happens on a copy. Run  entropy update  before you log out: the desktop may not start again without it")
        build = []
        if not new:
            return 1
    if not ui.confirm(f"update {ui.count(len(new), 'package')}?", opts.get("yes"), likely=True):
        return 1

    back = "it has no checkpoint to go back to"
    told.step("mark")
    was = None
    with contextlib.suppress(Stop):                 # what an upgrade that was cut off left is no state to go back to
        was = cut.get("checkpoint") and points.get(cut["checkpoint"])
    if points.base("system"):
        p = was or points.mark("system", f"before updating {ui.count(len(new), 'package')}", "update")
        try:
            points.prune(space=False)
        except (Stop, OSError) as e:
            warn(f"old checkpoints were not deleted: {e}")
        back = f"entropy reverse system {p['id']}   goes back to before it"
        note(f"checkpoint {p['id']}")
        told.tell(checkpoint=p["id"])
    else:
        told.skip("mark")
        warn("the system has no checkpoints on this disk, so this update cannot be taken back.")

    kept = cut["pacnew"] if "pacnew" in cut else pacnew()

    def begin(names):
        """Pacman may start: if it is cut off now, the next one knows what to finish."""
        note_down({"checkpoint": told.data["checkpoint"], "pacnew": kept, "log": size(PACMAN_LOG), "boot": boot(), "began": time.time(), **cut}, names=sorted({*cut.get("names", []), *names}),
                  later={**later, **again}, **{"in": False})

    def back_out():
        note_down(cut) if cut else through()

    def without_ours():
        """What is new, now that Entropy's releases are left out."""
        nonlocal build
        found = look()
        build = rebuild.after(found, where) if build else []
        if not found:
            raise Stop(f"{WHY[0]}, and nothing else is new", "try again later")
        warn(WHY[0])
        still()
        told.tell(**listed(found))
        return found

    # From here pacman's own lists are the new ones, until the upgrade is done or they go back.
    write(stamp, installed_stamp())
    os.rename(SYNC, old)
    try:
        copytree(f"{where}/sync", SYNC, ignore=lambda _, names: [n for n in names if n.startswith("download-")])
        # The files of a package that was cut off lie there and belong to nobody.
        flags = lambda: ["--noconfirm", "--overwrite", "*" if again else "/usr/share/entropy/desktop/*", *again]
        while keys := [n[0] for n in new if has_keys(n[0], n[1])]:
            told.step("keys", now=keys[0])
            told.no_stop()
            step("new signing keys first")
            begin(keys)
            with ui.unbroken(LOG):
                failed = pacman_real(["-S", "--noconfirm", *(["--overwrite", "*"] if {*keys} & {*again} else ["--needed"]), *keys], critical=True)
            if not failed or installed_stamp() == read(stamp):
                on_disk()
                back_out()
            if failed and installed_stamp() == read(stamp) and any(n[0] in keys and n[3] == source.RELEASES for n in new) and leave_out(where, ""):
                told.may_stop()
                new = without_ours()
                continue
            if failed:
                raise stop("the new signing keys did not install, so nothing else would verify", "the lines above say why; nothing else changed", "the log says why; nothing else changed")
            write(stamp, installed_stamp())
            told.may_stop()
            again = {n: how for n, how in again.items() if n not in keys}
            break
        else:
            told.skip("keys")
        while True:
            told.step("download", sum(n[4] for n in new), "bytes", meter=Download({n[5]: n[0] for n in new if n[4]}))
            step("downloading")
            get = ["-Suw", *flags()]
            if not pacman_real(get) or not pacman_real(get):        # the first try deletes files that arrived broken
                break
            ours = [n for n in new if n[3] == source.RELEASES]
            if not ours or not leave_out(where, ""):
                raise Stop("the download did not finish. Nothing changed", "try again; what arrived is kept")
            new = without_ours()        # perhaps it was only theirs that did not come
        needs = rebuild.tools(build) if build else []
        if build and (gone := rebuild.missing(needs)) and pacman_real(["-Sw", "--noconfirm", "--needed", *gone]):
            raise Stop("what it takes to build the desktop's shell for the new Qt did not arrive. Nothing changed", "try again; what arrived is kept")
        made = []
        if build or not opts.get("no-rehearsal"):         # the window tries nothing on a copy, but builds there
            from .rehearse import rehearse
            if call("stat", "-f", "-c", "%T", "/").stdout.strip() != "btrfs":
                raise Stop("this system is not on btrfs, so there is no quick copy to try the upgrade on", "entropy update --no-rehearsal   upgrades without trying")
            told.now(f"building {' and '.join(build)} for the new Qt" if build else "tried on a copy first")
            bad = rehearse([*LESS, "-Su", *flags()], person(), LOG, needs, not opts.get("no-rehearsal"))
            if bad:
                print(f"{ui.mark('bad')} the copy failed, so nothing changed here:")
                for x in bad[:10]:
                    print(ui.PAD + ui.cut(x, 400))
                full = os.statvfs("/")
                if full.f_bavail * full.f_frsize < 2 << 30 or any("free disk space" in x or "No space left" in x for x in bad):
                    raise stop("not updated: the disk is too full", "sudo pacman -Sc   and   entropy reverse prune   free some, then: entropy update",
                               "sudo pacman -Sc and entropy reverse prune free some", "the disk is too full for the copy, so nothing changed")
                raise stop("not updated", f"try again in a day or two, when the repositories have moved on; the whole log is {LOG}\nentropy update --no-rehearsal   does it anyway",
                           "try again in a day or two, when the repositories have moved on", f"the copy failed, so nothing changed here: {ui.cut(bad[0], 300)}")
            if not opts.get("no-rehearsal"):
                ui.done("the copy starts, shows a desktop and drives the card")
            made = rebuild.offer(SYNC)
        step("upgrading this system")
        began, start = time.time(), size(LOG)
        owed = os.path.exists(IMAGES)
        images = have("entropy-uki") and (owed or any(IMAGE.fullmatch(n[0]) for n in new))
        rest = list(dict.fromkeys([*(n[0] for n in new if n[0] not in keys), *made]))
        told.no_stop()
        told.step("install", len(rest), "packages", meter=Packages(rest, LOG))
        if images:
            write(IMAGES, "", sure=True)
        begin(rest)
        with ui.unbroken(LOG), Hold("shutdown:sleep:handle-lid-switch"):
            if pacman_real(["-Su", *flags()], critical=True):
                if installed_stamp() == read(stamp):
                    if images and not owed:
                        os.unlink(IMAGES)
                    back_out()
                    text, hint = why_not(start) if WINDOW else ("", "")
                    raise stop("pacman did not start the upgrade, so nothing changed", "the lines above say why; then: entropy update", hint, f"nothing was upgraded: {text}")
                raise stop("pacman stopped halfway through the upgrade. Do not restart yet",
                           f"entropy update   finishes it, once what the lines above say is fixed\n{back}", "the log says why; once that is fixed, try again finishes it")
            on_disk()
            note_down(read_json(INSTALL, {}), run=told.data["run"], later=later, **{"in": True})
        done.append(True)
    finally:
        lists_back(old, stamp) if not done else rmtree_quietly(old)

    if images:
        with Hold("shutdown:sleep:handle-lid-switch"):
            follow_with_images(new, began, back, told)
    else:
        told.skip("images")
    if later:
        waiting["later"] = later
    return ended({**cut, "pacnew": kept}, [n[0] for n in new], told, not_done(start) if WINDOW else [])


def ended(cut, names, told, failed=()):
    """What the upgrade needs now. What an earlier try had brought counts with it."""
    names = list(dict.fromkeys([*names, *cut.get("names", [])]))
    last = {"time": time.time(), "names": names, "pacnew": [x for x in pacnew() if x not in cut.get("pacnew", [])] if names or "pacnew" in cut else [],
            "restart": [n for n in names if RESTART.fullmatch(n)], "login": [n for n in names if LOGIN.fullmatch(n)]}
    write(f"{STATE}/last.json", json.dumps(last))
    trouble = [{"id": "log", "text": f"{ui.cut(', '.join(failed), 200)} did not finish", "command": f"less {LOG}"}] if failed else []
    told.tell(after={"restart": last["restart"], "login": last["login"], "settings": last["pacnew"], "trouble": trouble})
    return 0


def on_disk():
    """What was installed may still be in memory only, and empty after a power cut."""
    call("sync", "-f", "/", check=False)


def rmtree_quietly(path):
    from shutil import rmtree
    rmtree(path, ignore_errors=True)


# ---- what follows, as the person ---------------------------------------------------------------------------------

def hooks(name):
    """The person's own scripts for NAME: ~/.config/entropy/hooks/NAME, then what is in NAME.d, by name."""
    base = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), "entropy/hooks", name)
    more = sorted(os.listdir(base + ".d")) if os.path.isdir(base + ".d") else []
    found = [base, *(os.path.join(base + ".d", x) for x in more if not x.endswith(".sample"))]
    return [x for x in found if os.path.isfile(x)]


def orphans(opts):
    """Offer to remove what nothing needs any more. Never without being asked, and not while a package is only half there: pacman cannot read what
    that one needs."""
    if os.path.exists(INSTALL) or half_entries():
        return True
    names = call("pacman", "-Qtdq", check=False).stdout.split()
    if not names:
        return True
    ui.head("no longer needed by anything")
    note(ui.cut(", ".join(names), 400))
    if opts.get("yes") or not ui.tty():
        note("sudo pacman -Rns $(pacman -Qtdq)   removes them")
        return True
    if not ui.confirm(f"remove {ui.count(len(names), 'package')}?"):
        return True
    return loud("sudo", "pacman", "-Rns", "--noconfirm", "--", *names) == 0


def unasked(cmd, seconds, quiet=False, env=None):
    """Run it where nobody answers: no terminal, nothing to read, and an end when it takes too long. Its words go where ours go."""
    out = {"stdout": subprocess.DEVNULL, "stderr": subprocess.DEVNULL} if quiet else {}
    p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, start_new_session=True, env=env, **out)
    try:
        return p.wait(seconds)
    except (subprocess.TimeoutExpired, KeyboardInterrupt) as e:
        for sig in (signal.SIGTERM, signal.SIGKILL):
            with contextlib.suppress(OSError):
                os.killpg(p.pid, sig)
            with contextlib.suppress(subprocess.TimeoutExpired):
                p.wait(10)
                break
        if isinstance(e, KeyboardInterrupt):
            raise
        print(f"stopped after {seconds // 60} minutes")
        return 124


def after(opts, last, told, only=""):
    """What follows the packages, as the person. None of these steps stops the others. ONLY one of them, when it is tried again."""
    from contextlib import suppress
    told.step("aur" if only.startswith("aur") else "finish")
    # The desktop has steps and restart notes of its own, and its tools need to know where it is.
    os.environ.update({"ENTROPY_PATH": ENTROPY, "PATH": f"{ENTROPY}/bin:{os.environ.get('PATH', '/usr/bin')}"})
    if opts.get("yes"):
        os.environ["ENTROPY_UPDATE_UNATTENDED"] = "1"
    last["trouble"] = []

    def trouble(ident, what, cmd, why=""):
        last["trouble"].append((what, cmd))
        told.tell(trouble=[*told.data["trouble"], {"id": ident, "text": f"{what} did not finish{why and ': ' + why}", "command": cmd}])

    def do(ident, what, *cmd, quiet=False, minutes=20):
        if not have(cmd[0]) or (only and only != ident):
            return
        told.now(what.removeprefix("the desktop's ").removeprefix("restarting ").removeprefix("tools from "))
        # Quiet goes to nowhere, not into a pipe: a restarted shell would hold the pipe open for as long as it lives.
        hush = lambda: subprocess.run([tool(cmd[0]), *cmd[1:]], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
        try:
            code = unasked([tool(cmd[0]), *cmd[1:]], minutes * 60, quiet) if WINDOW else hush() if quiet else loud(*cmd)
        except KeyboardInterrupt:
            if not WINDOW:
                raise
            code = 130
        if code and what:
            trouble(ident, what, shlex.join(cmd))
    # Without a desktop, over ssh or on a console, the shell steps would wait a minute for one.
    desktop = os.path.isdir(f"/run/user/{os.getuid()}/hypr")
    step("finishing the desktop")
    if desktop and have("entropy-migrate") and call("entropy-migrate", "--pending", check=False).returncode == 0:
        do("", "", "entropy-restart-shell", quiet=True)     # migrations talk to the shell, so it should run the new code
    do("migrations", "the desktop's migrations", "entropy-migrate")
    if not WINDOW and not orphans(opts):
        trouble("unused", "removing unused packages", "sudo pacman -Rns $(pacman -Qtdq)")
    # The bar counts every package as news until the desktop has seen a first update, and keeps its mark until told.
    with suppress(OSError):
        write(os.path.expanduser("~/.local/state/entropy/done/first-update"), "")
    do("", "", "entropy-shell", "-q", "entropy.system-update", "clear", quiet=True)
    if desktop:
        do("services", "restarting services", "entropy-update-restart", "--services-only", quiet=True)
    for hook in hooks("post-update"):
        name = ui.clean(os.path.basename(hook))
        do("hook:" + re.sub(r"[^A-Za-z0-9 ._:@+/-]", "_", name)[:90], f"your hook {name}", "bash", hook)
    do("mise", "tools from mise", "mise", "up")
    if not only or only.startswith("aur"):
        programs(opts, told, trouble, only)
    do("", "", "entropy-restart-browser", "--quiet", quiet=True)


def programs(opts, told, trouble, only=""):
    """The AUR's, in one run of yay, so that the password is asked for once. yay goes on after a build that fails and gives up at
    everything else, so it runs again without those that failed. ONLY one, or "aur": all but those that have failed on their own.
    A recipe is fetched anew each time: one that was repaired keeps its version."""
    new, others, skip, ours = aur()
    show_others(others)
    was, failed = {n: v for n, v, _ in new}, {t["id"][4:] for t in told.data["trouble"] if t["id"].startswith("aur:")}
    rounds = [[n for n in was if only == f"aur:{n}" or not only.startswith("aur:") and n not in failed]]
    if not rounds[0]:
        told.skip("aur")
    end = time.time() + 4 * 3600
    while rounds:
        if not (names := rounds.pop(0)):
            continue
        told.step("aur", now=names[0], meter=Building())
        told.tell(stoppable=WINDOW)             # nobody answers yay in the window, and it installs through a dialog that asks for the password
        alone = ",".join(sorted({*skip, *was} - {*names}))
        cmd = ["yay", "-Sua", "--redownloadall", "--cleanafter", *(["--ignore", alone] if alone else []), "--sudo", "/usr/lib/entropy/aur-put", "--sudoflags=",
               *(["--noconfirm", "--batchinstall", "--sudoloop=false"] if WINDOW else ["--noconfirm"] if opts.get("yes") else [])]
        env = {**os.environ, "ENTROPY_SAME": " ".join(ours), "ENTROPY_ASK": tool("pkexec" if WINDOW else "sudo")}
        begin = size("/proc/self/fd/1") if WINDOW else 0
        try:
            code = unasked([tool(cmd[0]), *cmd[1:]], max(1, int(end - time.time())), env=env | {"LC_ALL": "C.UTF-8"}) if WINDOW else loud(*cmd, env=env)
        except KeyboardInterrupt:
            if not WINDOW:
                raise
            code = 130
        told.tell(stoppable=False)
        left = [n for n, v in installed(names).items() if was.get(n) == v] if code else []
        if not left:
            continue
        if not WINDOW and len(left) > 1 and ui.confirm("install them one by one?", opts.get("yes")):
            rounds += [[n] for n in left]
            continue
        if not WINDOW:                          # the lines above say why
            trouble("aur", f"{', '.join(left)} from the AUR", "entropy update")
            continue
        why, last, tried, refused = faults(since("/proc/self/fd/1", begin, last=16 << 20), left)
        rest = [n for n in left if n not in why]
        for n in why:
            trouble(f"aur:{n}", n, "entropy update", why[n])
        if code in (124, 130) or refused:
            if rest or not why:
                trouble("aur", "the AUR's programs", "entropy update", {124: "it took too long", 130: "stopped"}.get(code, "the password was not given"))
            break
        if why:
            rounds.append(rest)
        elif len(rest) == 1:
            trouble(f"aur:{rest[0]}", rest[0], "entropy update", last)
        elif tried:                             # pacman wanted none of them, and does not say because of which
            rounds += [[n] for n in rest]
        else:
            trouble("aur", "the AUR's programs", "entropy update", last)
    if any(t["id"].startswith("aur") for t in told.data["trouble"]):
        told.failed("aur")


def faults(said, names):
    """What yay SAID about those of NAMES that did not come in: ({name: why}, why the last one failed, whether it got as far as pacman,
    whether the password was not given). yay's own lines name the program; the last line before them that speaks of an error says why."""
    lines = [re.sub(r"\033\[[0-9;]*m", "", x.rsplit("\r", 1)[-1]).rstrip() for x in said.splitlines()]
    noise = re.compile(r"==> ERROR: A failure occurred in|error (making|installing|downloading sources): |g?make(\[\d+\])?: |ninja: |Errors occurred, no packages|error: (could not compile|aborting due to)|context: |.*exit status \d+$")

    def reason(end, begin=0):
        part = lines[begin:end]
        if "==> ERROR: Could not resolve all dependencies." in part and "==> Missing dependencies:" in part:
            after_ = part[len(part) - part[::-1].index("==> Missing dependencies:"):]
            return "it needs " + ", ".join(x[5:] for x in after_ if x.startswith("  -> "))
        found = [x for x in (y.strip().removeprefix("-> ") for y in part) if re.search(r"\b(error|fatal)\b", x, re.I) and not noise.match(x)]
        found = [x for x in found if re.search(r"\b(error|fatal)(\[\w+\])?:", x, re.I)] or found
        return ui.cut(re.sub(r"^(==> |error: |fatal: )+", "", found[-1], flags=re.I), 300) if found else ""

    why = {}
    for n in names:
        base = re.escape((re.search(r"^%BASE%\n(.+)", read(f"{LOCAL}/{n}-{installed([n]).get(n, '')}/desc"), re.M) or [n, n])[1])
        for at, line in enumerate(lines):
            if re.match(rf" -> error making: {base} ?- ?(exit|signal)", line):
                begin = max((i for i, x in enumerate(lines[:at]) if re.match(rf"==> Making package: {base} ", x)), default=0)
                why[n] = reason(at, begin) or "it does not build"
            elif re.match(rf" -> error fetching {base}: | -> .*\(required by: (.*, )?{base}[,)]", line):
                why[n] = reason(at + 2, at) or line[4:]
            elif re.match(rf"{re.escape(n)}: /.+ exists in filesystem|:: {re.escape(n)}-\S+ and \S+ are in conflict$", line):
                why[n] = line.removeprefix(":: ")
    tried = [x for x in lines if re.match(r"( -> )?error installing: ", x)]
    return why, reason(len(lines)) or "the log says more", bool(tried), any(re.search(r"exit status 12[67]$", x) for x in tried)


class Building:
    """The AUR program that yay is at, by what it prints into our own output."""
    def __call__(self):
        try:
            with open("/proc/self/fd/1", "rb") as f:
                f.seek(max(0, os.fstat(f.fileno()).st_size - (1 << 20)))
                found = re.findall(rb"^==> Making package: (\S+)", re.sub(rb"\033\[[0-9;]*m", b"", f.read()), re.M)
        except OSError:
            found = []
        return 0, found[-1].decode(errors="replace") if found else ""


def finish_alone(only=""):
    """What follows the packages, for the updater. Its words go to the log it gave us; how it went, to its folder."""
    root, mine = read_json(ROOT, {}), read_json(persons("person.json"), {})
    again = mine.get("run_of", "") if only else root.get("run", "")
    tries = mine.get("tries", 1) + 1 if mine.get("run_of") == again and mine.get("state") == "running" else 1
    left = [t for t in mine.get("trouble", []) if t.get("id") != only] if only else []
    keep = Awake(sudo=False)
    try:
        with Report(persons("person.json"), PERSONS, run_of=again, only=only, tries=tries, trouble=left) as told:
            if only:
                told.tell(steps=mine.get("steps") or [{**s, "state": "skipped"} for s in told.data["steps"]])
            after({"yes": True}, {}, told, only)
            finished(again)
    finally:
        keep.stop()
    return 0


def finished(run):
    """What follows the root part RUN is done, so nobody does it again."""
    with contextlib.suppress(OSError):
        write(os.path.expanduser("~/.local/state/entropy/updater/finished"), run)


def finish(last):
    print()
    for what, cmd in last["trouble"]:
        warn(f"{what} did not finish. Try again with  {cmd}")
    if last["pacnew"]:
        print(f"new versions of settings you changed, to compare with yours ({c('dim', 'sudo DIFFPROG=meld pacdiff')}):")
        for x in last["pacnew"]:
            note(x)
    if last["restart"]:
        ui.done(f"updated. Restart to finish: {', '.join(last['restart'][:6])}{' and more' if len(last['restart']) > 6 else ''}")
    elif last["login"]:
        ui.done(f"updated. Log out and in to finish: {', '.join(last['login'][:6])}")
    else:
        ui.done("updated. No restart needed")
    return 1 if last["trouble"] else 0
