"""Make an older system the one that starts next time.

The start-up command line names the root subvolume (rootflags=subvol=/@entropyos), so the older system has to carry that
name: a writable copy of the checkpoint takes it, and the running system steps aside as NAME.before until it is no longer
in use. Subvolumes nested in the root, .snapshots first of all, move along; they are in no snapshot."""
import ctypes
import fcntl
import os
import re
import time

from . import points
from .sysu import busy_lock, have, loud, mounted, read, run, tool
from .ui import Stop, note, step, unbroken, warn

TOP = "/run/entropy/disk"


def root_name():
    """The path of the root subvolume that the start-up command line names, without a leading slash."""
    for source in (read("/proc/cmdline"), read("/etc/entropy/cmdline"), read("/etc/kernel/cmdline")):
        flags = re.findall(r"\brootflags=(\S+)", source)
        m = re.search(r"(?:^|,)subvol=/?([^,]+)", flags[-1]) if flags else None
        if m:
            # Entropy Rewind runs a copy called NAME-rewind; the name to take is that of the system it belongs to.
            name = m[1].rstrip("/")
            return name.removesuffix("-rewind") if rewound() else name
    raise Stop("the start-up command line does not name the root subvolume, so there is nothing to swap",
               "it needs rootflags=subvol=/NAME, in /etc/entropy/cmdline")


def rewound():
    """The number of the checkpoint that Entropy Rewind started, or None."""
    m = re.search(r"\bentropy\.rewind=(\d+)", read("/proc/cmdline"))
    return m and m[1]


def device():
    return re.sub(r"\[.*\]$", "", run("findmnt", "-no", "SOURCE", "/").stdout.strip())


class Disk:
    """The top of the filesystem, mounted for as long as it is needed, by one of us at a time: the timer's tidying
    must not take it away from under a swap."""
    def __enter__(self):
        os.makedirs(TOP, 0o700, exist_ok=True)
        self.lock = open(f"{os.path.dirname(TOP)}/disk.lock", "w")
        fcntl.flock(self.lock, fcntl.LOCK_EX)
        if not mounted(TOP):
            run("mount", "-o", "subvolid=5", device(), TOP)
        return self

    def __exit__(self, *_):
        run("umount", "-l", TOP, check=False)
        self.lock.close()


def subvolume_id(path):
    return int(run("btrfs", "inspect-internal", "rootid", path).stdout)


def pending():
    """True when the next start uses another subvolume than the one running. Quick, and needs no root."""
    return os.path.exists("/run/entropy/next-system") and points.base("system") is not None


def check(point):
    root = points.root_of(point)
    kernels = [k for k in (os.listdir(f"{root}/usr/lib/modules") if os.path.isdir(f"{root}/usr/lib/modules") else []) if os.path.exists(f"{root}/usr/lib/modules/{k}/vmlinuz")]
    if not kernels or not os.path.lexists(f"{root}/usr/lib/systemd/systemd"):
        raise Stop(f"checkpoint {point['id']} does not hold a system that can start", "pick another: entropy reverse list")


def nested(top):
    """Subvolumes directly inside the subvolume at TOP, as paths relative to it."""
    out = run("btrfs", "subvolume", "list", "-o", top).stdout
    inside = os.path.relpath(top, TOP) + "/"
    names = [line.split(" path ", 1)[1] for line in out.splitlines() if " path " in line]
    return sorted(n[len(inside):] for n in names if n.startswith(inside))


def carry(old, new):
    """Move the subvolumes nested in OLD to the same places in NEW, where an empty folder stands for each."""
    for rel in nested(old):
        if rel.startswith("var/lib/entropy/rehearsal"):
            continue
        place = f"{new}/{rel}"
        above = os.path.dirname(place)
        # A link on the way would lead out of NEW, into the running system.
        if os.path.realpath(above) != os.path.normpath(os.path.join(os.path.realpath(new), os.path.dirname(rel))):
            continue
        if os.path.isdir(place) and not os.path.islink(place) and not os.listdir(place):
            os.rmdir(place)
        if not os.path.lexists(place):
            os.makedirs(above, exist_ok=True)
            os.rename(f"{old}/{rel}", place)


def retire(left, into):
    """Delete the subvolume LEFT, which serves no more. What is nested in it is in no checkpoint, so it moves to INTO
    first; whatever cannot move keeps LEFT, under a name that nothing deletes."""
    carry(left, into)
    if any(not r.startswith("var/lib/entropy/rehearsal") for r in nested(left)):
        kept = f"{left}.kept-{int(time.time())}"
        os.rename(left, kept)
        warn(f"{os.path.basename(left)} held subvolumes that have no place in the other system, so it stays as {os.path.basename(kept)}")
    else:
        run("btrfs", "-q", "subvolume", "delete", "-R", left)


def exchange(a, b):
    """Two names change places at once, so the one the computer starts from is never missing."""
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.renameat2(-100, os.fsencode(a), -100, os.fsencode(b), 2):        # RENAME_EXCHANGE
        raise OSError(ctypes.get_errno(), os.strerror(ctypes.get_errno()), a)


def show_snapshots(name):
    """The running system keeps seeing the checkpoints when their subvolume is not inside it: after a swap, which moves
    it, and in a rewind, which runs a copy."""
    if not os.path.isdir("/.snapshots") or not os.listdir("/.snapshots"):
        os.makedirs("/.snapshots", 0o750, exist_ok=True)
        if not mounted("/.snapshots"):
            run("mount", "-o", f"subvol=/{name}/.snapshots", device(), "/.snapshots", check=False)


def images(root):
    """Build the start-up images of the system in ROOT, from inside it."""
    if not have("entropy-uki"):
        warn("entropy-uki is not installed, so the start-up images stay as they are")
        return
    from .rehearse import inside
    if not os.path.ismount("/efi"):
        run("mount", "/efi", check=False)
    step("building its start-up images")
    if inside(root, [tool("entropy-uki"), "build"], binds=["/efi:/efi"] if os.path.ismount("/efi") else [], real=True, start_new_session=True).returncode:
        raise Stop("the start-up images did not build", "fix what the lines above say, then: sudo entropy-uki build")


def mark_by_hand(top, reason):
    """A checkpoint of a system that is not running, written the way snapper writes its own."""
    from datetime import datetime, timezone
    snaps = points.folder("system")
    num = max([int(n) for n in os.listdir(snaps) if n.isdigit()], default=0) + 1
    os.mkdir(f"{snaps}/{num}", 0o755)
    run("btrfs", "-q", "subvolume", "snapshot", "-r", top, f"{snaps}/{num}/snapshot")
    with open(f"{snaps}/{num}/info.xml", "w") as f:
        f.write(f"""<?xml version="1.0"?>
<snapshot>
  <type>single</type>
  <num>{num}</num>
  <date>{datetime.now(timezone.utc):%Y-%m-%d %H:%M:%S}</date>
  <description>{reason}</description>
  <userdata>
    <key>entropy_kind</key>
    <value>undo</value>
  </userdata>
</snapshot>
""")
    run("systemctl", "try-restart", "snapperd", check=False)
    return points.get(f"system:{num}")


def homes(root):
    """The system in ROOT, from before Entropy had its own names, gives the homes theirs back when it starts (docs/omarchy.md)."""
    move = "/usr/lib/entropy/entropy-move-home"
    if os.path.exists(f"{root}/usr/share/omarchy/shell/shell.qml") and os.path.exists(move):
        run(move, "--into", root, hint="the settings in the homes would not fit that system; nothing changed")


def installing():
    """The update's lock, held for as long as the returned file stays open, so that no upgrade starts meanwhile."""
    lock = busy_lock("update")
    if not lock or (os.path.exists("/var/lib/pacman/db.lck") and run("pgrep", "-x", "pacman|yay|paru|pamac.*", check=False).returncode == 0):
        raise Stop("packages are being installed right now", "wait until that is done, then run this again")
    return lock


def swap(point):
    """Prepare POINT's system for the next start; None is the one running now, in a rewind. Returns the checkpoint of
    the system that has the name today."""
    name, reason = root_name(), f"before going back to {point['id'] if point else 'system:' + rewound()}"
    lock = installing()
    if pending():
        cancel(quiet=True, locked=True)
    with Disk(), unbroken():
        now, new, before = f"{TOP}/{name}", f"{TOP}/{name}.next", f"{TOP}/{name}.before"
        if not os.path.isdir(now):
            raise Stop(f"the disk has no subvolume {name}, although the start-up command line names it", "sudo btrfs subvolume list /   shows what is there")
        undo = mark_by_hand(now, reason) if rewound() else points.mark("system", reason, "undo")
        for left in (new, before):
            if os.path.isdir(left):
                if subvolume_id(left) == subvolume_id("/"):
                    raise Stop(f"the running system is {name}.before already", "restart first")
                retire(left, now)
        # The mounted view of the snapshot, whether .snapshots is nested in the root or a subvolume of its own.
        run("btrfs", "-q", "subvolume", "snapshot", points.root_of(point) if point else "/", new)
        try:
            os.unlink(f"{new}/var/lib/pacman/db.lck")   # the checkpoint came from inside a pacman run
        except FileNotFoundError:
            pass
        homes(new)
        exchange(new, now)
        try:
            os.rename(new, before)
            carry(before, now)
            show_snapshots(name)
            os.makedirs("/run/entropy", exist_ok=True)
            open("/run/entropy/next-system", "w").close()
            images(now)
        except BaseException as e:
            put_back(name)
            if have("entropy-uki"):
                loud("entropy-uki", "build")        # in case the first of them was already replaced
            if not isinstance(e, (Stop, OSError)):
                raise
            raise Stop(f"{e}. The running system stays", "nothing changed; the lines above say why")
    del lock
    return undo


def put_back(name):
    """The system that stepped aside takes its name again. A swap that stopped early may have left it as NAME.next."""
    now = f"{TOP}/{name}"
    before = next(p for p in (f"{TOP}/{name}.before", f"{TOP}/{name}.next") if os.path.isdir(p))
    # Only our own second view of the checkpoints, not a mount from /etc/fstab.
    if mounted("/.snapshots") and subvolume_id("/.snapshots") in [subvolume_id(f"{now}/{r}") for r in nested(now) if r == ".snapshots"]:
        run("umount", "-l", "/.snapshots")
    carry(now, before)
    exchange(before, now)
    retire(before, now)
    try:
        os.unlink("/run/entropy/next-system")
    except FileNotFoundError:
        pass


def cancel(quiet=False, locked=False):
    """Before a restart: the running system is the next one after all."""
    name = root_name()
    lock = None if locked else installing()
    with Disk(), unbroken():
        if not os.path.isdir(f"{TOP}/{name}.before"):
            raise Stop(f"the system that stepped aside is gone from the disk ({name}.before)", "entropy reverse system   picks one")
        put_back(name)
        if not quiet and have("entropy-uki"):
            step("building the start-up images again")
            if inside_here(["entropy-uki", "build"]):
                raise Stop("the start-up images did not build", "fix what the lines above say, then: sudo entropy-uki build")
    del lock
    if not quiet:
        note("the running system starts next time too.")
    return 0


def inside_here(cmd):
    """Run CMD on the running system, out of the terminal's reach."""
    import subprocess
    try:
        return subprocess.run([tool(cmd[0]), *cmd[1:]], start_new_session=True).returncode
    except FileNotFoundError:
        return 127


def tidy():
    """Delete the system that stepped aside once another one runs, the copy of the last rewind, and what a cut rehearsal
    left. Runs from the timer."""
    if run("stat", "-f", "-c", "%T", "/", check=False).stdout.strip() != "btrfs":
        return
    lock = busy_lock("update")
    if not lock:
        return                                      # its rehearsal is not left over; next time
    from .rehearse import clear
    clear()
    try:
        name = root_name()
    except Stop:
        return
    with Disk():
        # Only when the running system is the one that carries the name; the undo checkpoint keeps the old one's files.
        if os.path.isdir(f"{TOP}/{name}") and subvolume_id(f"{TOP}/{name}") == subvolume_id("/"):
            for old in (f"{TOP}/{name}.before", f"{TOP}/{name}.next", f"{TOP}/{name}-rewind"):
                if os.path.isdir(old):
                    try:
                        retire(old, f"{TOP}/{name}")
                    except (Stop, OSError) as e:
                        warn(f"{os.path.basename(old)} stays for now: {e}")
