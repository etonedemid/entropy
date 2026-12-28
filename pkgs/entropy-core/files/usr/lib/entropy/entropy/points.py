"""Checkpoints: btrfs snapshots that snapper keeps. Listing reads snapper's own files, which takes a few milliseconds;
making and deleting go through snapper, whose ALLOW_GROUPS lets the wheel group do both without a password."""
import contextlib
import fcntl
import os
import re
import time

from .sysu import have, read, read_json, run, settings, tool, write
from .ui import Stop, warn

CONFIG = {"home": "home", "system": "root"}         # scope -> snapper's name for it
ETC = os.environ.get("ENTROPY_SNAPPER_ETC", "/etc/snapper/configs")
HELD = os.environ.get("ENTROPY_HELD", "/var/lib/entropy/checkpoints/held.json")
KINDS = ("agent", "update", "manual", "undo", "timeline")
DAY = 86400
FOREIGN = set()     # ids of snapshots something else made, such as another system that shares this home: shown, never pruned


def limits():
    s = settings("/etc/entropy/checkpoints.conf")

    def number(name, default):
        try:
            return max(1, int(s.get(name, default)))
        except ValueError:
            return default
    return {"home_gib": number("HOME_GIB", 60), "home_days": number("HOME_DAYS", 14), "home_count": number("HOME_COUNT", 100),
            "system_count": number("SYSTEM_COUNT", 10)}


def base(scope):
    """The folder SCOPE's snapshots are taken of, or None while snapper does not know it."""
    return settings(f"{ETC}/{CONFIG[scope]}").get("SUBVOLUME")


def need(scope):
    if not (b := base(scope)):
        raise Stop(f"there are no checkpoints for {'your home' if scope == 'home' else 'the system'} on this computer yet",
                   "sudo systemctl restart entropy-checkpoints   sets them up, when the disk is btrfs")
    return b


def scope_of(path):
    """The scope whose snapshots hold PATH: the longest matching folder on the same filesystem tree, or None."""
    best = None
    for s in CONFIG:
        b = base(s)
        if b and (path == b or path.startswith(b.rstrip("/") + "/")) and (best is None or len(b) > len(base(best))):
            best = s
    if best:
        p = path
        while not os.path.lexists(p):
            p = os.path.dirname(p)
        if os.path.islink(p) or not os.path.isdir(p):
            p = os.path.dirname(p)
        if os.stat(p).st_dev != os.stat(base(best)).st_dev:
            return None                             # another disk, or a nested subvolume
    return best


def _text(xml, tag):
    m = re.search(rf"<{tag}>(.*?)</{tag}>", xml, re.S)
    if not m:
        return ""
    s = re.sub(r"&#(x?)([0-9A-Fa-f]+);", lambda n: chr(int(n[2], 16 if n[1] else 10)), m[1])
    for a, b in (("&lt;", "<"), ("&gt;", ">"), ("&quot;", '"'), ("&apos;", "'"), ("&amp;", "&")):
        s = s.replace(a, b)
    return s


def quote(path):
    return "".join(chr(b) if chr(b).isascii() and (chr(b).isalnum() or chr(b) in "/._-~") else f"%{b:02X}" for b in os.fsencode(path))


def unquote(text):
    return os.fsdecode(re.sub(rb"%([0-9A-F]{2})", lambda m: bytes([int(m[1], 16)]), text.encode()))


def _point(scope, folder, num):
    xml = read(f"{folder}/{num}/info.xml")
    m = re.search(r"<date>(\d+)-(\d+)-(\d+) (\d+):(\d+):(\d+)</date>", xml)
    if not m or not os.path.isdir(f"{folder}/{num}/snapshot"):
        return None                                 # being made or being deleted right now
    from calendar import timegm
    data = dict(re.findall(r"<key>(.*?)</key>\s*<value>(.*?)</value>", xml, re.S))
    if "entropy_kind" not in data:
        FOREIGN.add(f"{scope}:{num}")
    kind = data.get("entropy_kind") or ("timeline" if _text(xml, "cleanup") == "timeline" else
                                        "update" if _text(xml, "type") in ("pre", "post") else "manual")
    return {"id": f"{scope}:{num}", "scope": scope, "time": timegm(tuple(map(int, m.groups()))), "kind": kind,
            "reason": _text(xml, "description") or "Checkpoint", "path": unquote(data["entropy_path"]) if data.get("entropy_path") else None,
            "pinned": data.get("entropy_pinned") == "yes"}


def folder(scope):
    return os.path.join(base(scope), ".snapshots")


@contextlib.contextmanager
def alone(*scopes):
    """One going back, clean-up or deletion at a time, for the person and for root alike: a lock on the folders that
    hold the checkpoints, so that none goes away under a running one."""
    held = []
    try:
        for scope in scopes or CONFIG:
            if base(scope):
                try:
                    fd = os.open(folder(scope), os.O_RDONLY | os.O_DIRECTORY)
                except OSError:
                    continue                        # not ours to see: whatever needs it says so
                held.append(fd)
                try:
                    fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                except OSError:
                    raise Stop("something else is going back or cleaning up checkpoints right now", "wait until it is done, then run this again")
        yield
    finally:
        for fd in held:
            os.close(fd)


def number(point):
    return int(point["id"].split(":")[1])


def root_of(point):
    """The folder in which POINT's files are."""
    return f"{folder(point['scope'])}/{number(point)}/snapshot"


def every(scopes=("home", "system"), temporary=False):
    """All checkpoints, newest first."""
    found = []
    for scope in scopes:
        if not base(scope):
            continue
        f = folder(scope)
        try:
            names = [n for n in os.listdir(f) if n.isdigit()]
        except FileNotFoundError:
            continue
        except PermissionError:
            raise Stop("you are not allowed to see the checkpoints", "your user must be in the wheel group: sudo usermod -aG wheel $USER, then log in again")
        found += filter(None, (_point(scope, f, n) for n in names))
    if not temporary:
        found = [p for p in found if p["kind"] != "temp"]
    return sorted(found, key=lambda p: (p["time"], number(p)), reverse=True)


def get(ident):
    """The checkpoint called IDENT: home:42, system:7, or a bare number when only one scope has it."""
    points = every()
    found = [p for p in points if ident in (p["id"], p["id"].split(":")[1])]
    if len(found) == 1:
        return found[0]
    if found:
        raise Stop(f"both your home and the system have a checkpoint {ident}", f"say home:{ident} or system:{ident}")
    raise Stop(f"there is no checkpoint {ident}", "entropy reverse list   shows them")


def mark(scope, reason, kind="manual", path=None, pinned=False):
    """Make a checkpoint and return it."""
    need(scope)
    data = [f"entropy_kind={kind}"]
    if path:
        data.append(f"entropy_path={quote(path)}")
    if pinned:
        data.append("entropy_pinned=yes")
    reason = re.sub(r"[\x00-\x1f\x7f\udc80-\udcff]+", " ", reason).strip()[:200] or "Checkpoint"
    p = run("snapper", "-c", CONFIG[scope], "create", "--print-number", "--description", reason, "--userdata", ",".join(data), check=False, timeout=120)
    num = p.stdout.strip()
    if p.returncode or not num.isdigit():
        words = (p.stderr.strip() or "it gave no number").split("\n")[-1].rstrip(".")
        hint = ""
        if "permission" in words.lower():
            hint = "your user must be in the wheel group"
        elif full(base(scope)):
            hint = "the disk is full: entropy reverse prune frees old checkpoints, or delete something large"
        raise Stop(f"could not make a checkpoint: {words}", hint)
    return _point(scope, folder(scope), num)


def full(path, spare=256 << 20):
    s = os.statvfs(path)
    return s.f_bavail * s.f_frsize < spare


def pin(point, on=True):
    run("snapper", "-c", CONFIG[point["scope"]], "modify", "--userdata", f"entropy_pinned={'yes' if on else ''}", number(point))


def delete(points):
    """Delete checkpoints. One that is gone already is fine."""
    for p in points:
        r = run("snapper", "-c", CONFIG[p["scope"]], "delete", number(p), check=False, timeout=300)
        if r.returncode and os.path.isdir(root_of(p)):
            raise Stop(f"could not delete checkpoint {p['id']}: {(r.stderr.strip() or 'snapper gave no reason').splitlines()[-1]}",
                       f"try again in a moment; sudo snapper -c {CONFIG[p['scope']]} delete {number(p)}   says more")


# ---- keeping them small --------------------------------------------------------------------------------------

def held():
    """Bytes each home checkpoint alone keeps from being freed, as last measured: {"42": {"next": 43, "bytes": 7}}."""
    return read_json(HELD, {}).get("home") or {}


def used(points=None):
    h = held()
    return sum(h[n]["bytes"] or 0 for n in (str(number(p)) for p in (points if points is not None else every(("home",)))) if n in h)


def stream_bytes(older, newer, deadline):
    """How much file data OLDER has that NEWER no longer has. `btrfs send --no-data` names every such extent without
    reading it, and skips whatever both share, so this takes moments where `btrfs filesystem du` takes an hour."""
    import subprocess
    from struct import unpack_from
    p = subprocess.Popen([tool("btrfs"), "-q", "send", "--no-data", "-p", newer, older], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    total, buf, skip = 0, b"", 17                   # the stream's own header: a 13 byte name and a version
    try:
        while chunk := p.stdout.read(1 << 20):
            buf, at = buf + chunk, 0
            if skip:
                at, skip = skip, 0
            while len(buf) - at >= 10:
                size, cmd = unpack_from("<IH", buf, at)
                if len(buf) - at < 10 + size:
                    break
                if cmd == 22:                       # UPDATE_EXTENT, attributes are (type, length, data); 4 is the size
                    a, end = at + 10, at + 10 + size
                    while a + 4 <= end:
                        kind, length = unpack_from("<HH", buf, a)
                        if kind == 4 and length == 8:
                            total += unpack_from("<Q", buf, a + 4)[0]
                        a += 4 + length
                at += 10 + size
            buf = buf[at:]
            if time.monotonic() > deadline:
                return None
        return total if p.wait() == 0 else None
    finally:
        p.kill()
        p.wait()
        p.stdout.close()


def measure(seconds=180):
    """Bring the numbers in held() up to date. Root only. A checkpoint holds what the one after it no longer has;
    the newest is compared with the home as it is now."""
    points = every(("home",), temporary=True)[::-1]
    b = need("home")
    now = f"{folder('home')}/.now"
    if os.path.isdir(now):
        run("btrfs", "-q", "subvolume", "delete", now)
    old, new, deadline = held(), {}, time.monotonic() + seconds
    if points:
        run("btrfs", "-q", "subvolume", "snapshot", "-r", b, now)
    try:
        for i, p in enumerate(points):
            n = str(number(p))
            following = number(points[i + 1]) if i + 1 < len(points) else 0
            known = old.get(n)
            if known and following and known.get("next") == following and known["bytes"] is not None:
                new[n] = known
                continue
            left = root_of(points[i + 1]) if following else now
            new[n] = {"next": following, "bytes": stream_bytes(root_of(p), left, deadline)}
            if new[n]["bytes"] is None and known:
                new[n]["bytes"] = known["bytes"]    # better an old number than none
    finally:
        if os.path.isdir(now):
            run("btrfs", "-q", "subvolume", "delete", now, check=False)
    import json
    write(HELD, json.dumps({"home": new, "updated": int(time.time())}))
    return new


def excess(points, lim, now=None):
    """Which checkpoints the rules drop, each with the reason. Pinned ones stay, and so do the checkpoints before the
    last 3 agent sessions and, for a day, the one that undoes the last time you went back."""
    now = now or time.time()
    out, points = [], [p for p in points if p["id"] not in FOREIGN]
    home = [p for p in points if p["scope"] == "home"]
    agents = [p for p in home if p["kind"] == "agent"][:3]
    undo = [p for p in home if p["kind"] == "undo" and p["time"] > now - DAY][:3]
    safe = {p["id"] for p in agents + undo} | {p["id"] for p in home if p["pinned"]}
    kept = []
    for p in home:                                  # newest first
        if p["kind"] == "temp":
            if p["time"] < now - 3600:
                out.append((p, "left over"))
        elif p["id"] in safe:
            kept.append(p)
        elif p["time"] < now - lim["home_days"] * DAY:
            out.append((p, f"older than {lim['home_days']} days"))
        elif len(kept) >= lim["home_count"]:
            out.append((p, f"more than {lim['home_count']}"))
        else:
            kept.append(p)
    h, limit = held(), lim["home_gib"] << 30
    total = used(kept)
    for p in kept[::-1]:                            # oldest first
        if total <= limit:
            break
        if p["id"] not in safe:
            total -= (h.get(str(number(p))) or {}).get("bytes") or 0
            out.append((p, f"over {lim['home_gib']} GiB"))
    system = [p for p in points if p["scope"] == "system"]
    out += [(p, "left over") for p in system if p["kind"] == "temp" and p["time"] < now - 3600]
    # Many small installations must not push out the way back from the last upgrades.
    safe = {p["id"] for p in [p for p in system if p["kind"] == "update"][:3]}
    system = [p for p in system if not p["pinned"] and p["kind"] != "temp"]
    out += [(p, f"more than {lim['system_count']}") for p in system[lim["system_count"]:] if p["id"] not in safe]
    return out


def sweep():
    """snapper leaves the folder of the highest number behind when it deletes that one, so numbers never repeat."""
    for scope in filter(base, CONFIG):
        f = folder(scope)
        for n in sorted(int(n) for n in os.listdir(f) if n.isdigit())[:-1]:
            if not os.listdir(f"{f}/{n}"):
                os.rmdir(f"{f}/{n}")


def prune(dry=False, say=lambda p, why: None, space=True):
    """Apply the rules and return what went. As root the space is measured first, and again after deleting for space,
    because what one checkpoint held may now be held by the one before it. Without SPACE it does not stop to measure."""
    with alone() if not dry else contextlib.nullcontext():
        return _prune(dry, say, space)


def _prune(dry, say, space):
    gone = []
    for _ in range(5):
        if os.geteuid() == 0 and base("home") and space and not dry:
            try:
                measure()
            except (OSError, Stop) as e:            # a full disk, which deleting is what helps against
                warn(f"the space the checkpoints take could not be measured: {e}")
        batch = excess(every(temporary=True), limits())
        for p, why in batch:
            say(p, why)
            if not dry:
                delete([p])
            gone.append(p)
        if os.geteuid() == 0 and not dry:
            try:
                sweep()
            except OSError:
                pass
        if dry or os.geteuid() != 0 or not any("GiB" in why for _, why in batch):
            break
    return gone


# ---- setting up ------------------------------------------------------------------------------------------------

def setup():
    """Give snapper its two configurations where the disk allows it. Root only; safe to run at every start."""
    done = []
    for scope, path in (("home", "/home"), ("system", "/")):
        name = CONFIG[scope]
        if not os.path.ismount(path) and scope == "home":
            continue                                # /home is part of the system: a system checkpoint holds it
        if os.stat(path).st_ino != 256 or run("stat", "-f", "-c", "%T", path).stdout.strip() != "btrfs":
            continue
        snaps = os.path.join(path, ".snapshots")
        if not os.path.exists(snaps):
            run("btrfs", "-q", "subvolume", "create", snaps)
        elif os.stat(snaps).st_ino != 256:
            os.rmdir(snaps)                         # the empty folder that stands for a subvolume inside a snapshot
            run("btrfs", "-q", "subvolume", "create", snaps)
        if not base(scope):
            write(f"{ETC}/{name}", TEMPLATE.replace("PATH", path))
            done.append(scope)
        os.chmod(snaps, 0o750)
        if have("setfacl"):
            run("setfacl", "-m", "g:wheel:rx", snaps, check=False)
        listed = settings("/etc/conf.d/snapper").get("SNAPPER_CONFIGS", "").split()
        if name not in listed:
            text = re.sub(r"^SNAPPER_CONFIGS=.*\n?", "", read("/etc/conf.d/snapper"), flags=re.M)
            write("/etc/conf.d/snapper", f'{text}SNAPPER_CONFIGS="{" ".join([*listed, name])}"\n')
    if done:
        run("systemctl", "try-restart", "snapperd", check=False)
    return done


TEMPLATE = '''# Written by entropy. `entropy reverse` makes and prunes these snapshots; its limits are in /etc/entropy/checkpoints.conf.
SUBVOLUME="PATH"
FSTYPE="btrfs"
QGROUP=""
UNIQUE_NUMBERS="yes"
ALLOW_USERS=""
ALLOW_GROUPS="wheel"
SYNC_ACL="yes"
BACKGROUND_COMPARISON="no"
NUMBER_CLEANUP="yes"
NUMBER_MIN_AGE="3600"
NUMBER_LIMIT="10"
NUMBER_LIMIT_IMPORTANT="5"
TIMELINE_CREATE="no"
TIMELINE_CLEANUP="yes"
TIMELINE_MIN_AGE="3600"
TIMELINE_LIMIT_HOURLY="10"
TIMELINE_LIMIT_DAILY="7"
TIMELINE_LIMIT_WEEKLY="0"
TIMELINE_LIMIT_MONTHLY="0"
TIMELINE_LIMIT_YEARLY="0"
EMPTY_PRE_POST_CLEANUP="yes"
EMPTY_PRE_POST_MIN_AGE="3600"
'''
