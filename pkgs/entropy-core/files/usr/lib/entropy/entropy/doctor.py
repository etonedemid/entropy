"""entropy doctor: look for problems, and name the command that fixes each. It changes nothing itself."""
import json
import os
import re

from . import points, ui
from .sysu import have, read, settings, tool
from .sysu import run as call
from .ui import c

USAGE = """entropy doctor
look for problems and say what fixes each one. It changes nothing. The exit status is 1 when it found something.

      --json       print JSON for programs
  -h, --help       this text

the start-up images need the administrator password to look at: sudo entropy doctor
"""
OVERLAY, SUMS, LAID = "/usr/share/entropy/overlay", "/usr/share/entropy/overlay.sums.d", "/var/lib/entropy/overlay.laid"
GIB = 1 << 30
OOMD = "d989611b15e44c9dbf31e3c81256e4ed"       # "systemd-oomd killed 35 process(es) in this unit", from the manager of the unit


# Each check yields (level, what is wrong, the command or advice that fixes it). Levels: bad, warn, skip.

def services():
    for scope in ([], ["--user"]):
        if scope and (os.geteuid() == 0 or not os.environ.get("XDG_RUNTIME_DIR")):
            continue
        p = call("systemctl", *scope, "list-units", "--state=failed", "--plain", "--no-legend", "--no-pager", check=False, timeout=10)
        for line in p.stdout.splitlines():
            if unit := line.split()[:1]:
                sudo, journal = ("", "journalctl --user -b -u") if scope else ("sudo ", "journalctl -b -u")
                yield "bad", f"{unit[0]} failed", f"{journal} {unit[0]}   says why; {sudo}systemctl {' '.join([*scope, 'restart', unit[0]])}"


def memory():
    """What systemd-oomd ended within a day. It goes by swap, so that is seldom the program that took the memory."""
    p = call("journalctl", "-q", "--no-pager", "--since", "-1day", "-o", "json", "--output-fields=USER_UNIT,UNIT", f"MESSAGE_ID={OOMD}", check=False, timeout=10)
    ended = []
    for line in p.stdout.splitlines():
        entry = json.loads(line)
        unit = entry.get("USER_UNIT") or entry.get("UNIT")
        if isinstance(unit, str) and not unit.endswith(".slice"):       # a slice is only told that one of its units was meant
            ended.append(f"{program_of(unit)} ({ui.when(int(entry['__REALTIME_TIMESTAMP']) // 10**6)})")
    if ended:
        ended.reverse()
        yield "warn", f"memory was short, and systemd-oomd ended {', '.join(ended[:4])}{' and more' if len(ended) > 4 else ''}", "journalctl -u systemd-oomd --since -1day   says how full memory and swap were"


def program_of(unit):
    """app-Hyprland-google\\x2dchrome-5ab4d154.scope is google-chrome."""
    stem = unit.rpartition(".")[0]
    if stem.startswith("agent-"):
        return "an agent"
    if not stem.startswith("app-"):
        return stem
    parts = stem.split("-")
    if len(parts) > 2 and re.fullmatch("[0-9a-f]{8}|[0-9]+", parts[-1]):    # a process, or uwsm's
        parts.pop()
    name = re.sub(rb"\\x([0-9a-f]{2})", lambda m: bytes([int(m[1], 16)]), parts[-1].partition("@")[0].encode())
    return name.decode(errors="replace") or stem


def space():
    seen = set()
    for path in ("/", "/home", "/boot", "/efi", "/nix"):
        if not os.path.ismount(path) and path != "/":
            continue
        try:
            s, dev = os.statvfs(path), os.stat(path).st_dev
        except OSError:
            continue
        key = (s.f_blocks, s.f_bfree)               # subvolumes of one disk report the same numbers
        if key in seen or not s.f_blocks:
            continue
        seen.add(key)
        free, share = s.f_bavail * s.f_frsize, s.f_bavail / s.f_blocks
        small = s.f_blocks * s.f_frsize < 8 * GIB
        if (free < 100 << 20) if small else (free < 10 * GIB or share < 0.03):
            fix = "sudo entropy-uki build   removes what is left over there" if small else "entropy reverse prune   and   sudo pacman -Sc   free some; filelight shows what is large"
            yield "bad" if free < (30 << 20 if small else 3 * GIB) else "warn", f"{path} has only {ui.size(free)} free", fix


def driver():
    kernel = os.uname().release
    if not os.path.isdir(f"/usr/lib/modules/{kernel}"):
        yield "warn", f"the running kernel {kernel} was replaced by an update, so new hardware may not be recognized", "restart the computer"
    loaded = read("/sys/module/nvidia/version").strip()
    libs = [m[1] for m in (re.fullmatch(r"libnvidia-ml\.so\.(\d+\.[\d.]+)", n) for n in os.listdir("/usr/lib")) if m]
    if loaded and libs and loaded not in libs:
        yield "bad", f"the NVIDIA driver on the disk is {libs[0]} and the running one is {loaded}, so new programs cannot use the card", "restart the computer"
    if not loaded and libs and nvidia_card() and os.path.isdir(f"/usr/lib/modules/{kernel}"):
        yield "bad", "the NVIDIA module is not loaded although there is a card", "sudo modprobe nvidia   says why; entropy reverse system   goes back to a system where it worked"


def nvidia_card():
    base = "/sys/bus/pci/devices"
    return os.path.isdir(base) and any(read(f"{base}/{d}/vendor").strip() == "0x10de" and read(f"{base}/{d}/class").startswith("0x03") for d in os.listdir(base))


def leftovers():
    """Settings files a package brought but did not put in place, in /etc."""
    found = []
    for d, _, files in os.walk("/etc"):
        found += [os.path.join(d, f) for f in files if f.endswith((".pacnew", ".pacsave"))]
    return sorted(found)


def configs():
    new = [f for f in leftovers() if f.endswith(".pacnew")]
    if new:
        yield "warn", f"{ui.count(len(new), 'settings file has a newer version', 'settings files have newer versions')} beside yours: {', '.join(new[:4])}{' and more' if len(new) > 4 else ''}", "sudo DIFFPROG=meld pacdiff   compares them one by one"


def packages():
    if os.path.exists("/var/lib/pacman/db.lck") and call("pgrep", "-x", "pacman|yay|paru|pamac.*", check=False).returncode:
        yield "bad", "a package manager stopped halfway and left its lock behind", "sudo rm /var/lib/pacman/db.lck   then   entropy update"
    last = updated()
    if last and __import__("time").time() - last > 45 * 86400:
        yield "warn", f"the last update was {ui.ago(last)}", "entropy update"


def updated():
    """When packages last changed on this computer. pacman touches this folder with every one."""
    try:
        return int(os.stat("/var/lib/pacman/local").st_mtime)
    except OSError:
        return None


def which():
    from . import systemback
    if systemback.pending():
        yield "warn", "the next start uses another system than the one running", "restart to use it, or   entropy reverse undo   to stay here"
    if os.path.exists("/etc/tmpfiles.d/entropy-bridge.conf"):     # /usr/lib/entropy/change-over
        yield "warn", "the new desktop is installed and the one from before still runs", "restart the computer"
    if number := systemback.rewound():
        yield "warn", f"this is a copy of checkpoint system:{number}, started by Entropy Rewind. What you change in the system goes with it; your files are the usual ones", "entropy reverse system   makes it stay; a restart leaves it"


def startup():
    if not have("entropy-uki"):
        return
    root = os.geteuid() == 0
    p = call(*([] if root else ["sudo", "-n"]), tool("entropy-uki"), "status", "--json", check=False, timeout=60)
    try:
        s = json.loads(p.stdout)
    except ValueError:
        # Whether sudo wants a password is only worth a question of its own when there is no answer.
        if not root and call("sudo", "-n", "true", check=False).returncode:
            yield "skip", "the start-up images were not looked at: that needs the password", "sudo entropy doctor"
            return
        yield "bad", f"entropy-uki does not say how the start-up images are: {(p.stderr.strip() or 'no answer').splitlines()[-1]}", "sudo entropy-uki status"
        return
    if not s.get("mounted"):
        yield "bad", f"{s.get('esp', '/efi')} is not mounted, so updates cannot place start-up images", f"sudo mount {s.get('esp', '/efi')}"
        return
    images = {i["name"]: i for i in s.get("images", [])}
    build = "sudo entropy-uki build"
    if "entropyos" not in images:
        yield "bad", "the start-up image of Entropy is missing: the computer would not start into it", build
    if "entropyos-rewind" not in images:
        yield "warn", "the start-up image of Rewind is missing: a system that does not start could not be taken back", build
    for name, i in images.items():
        if not i["signed"] and s.get("secure_boot"):
            yield "bad", f"{name}.efi is not signed and Secure Boot is on, so the computer would refuse it", f"{build}   signs it"
        elif not i["current"]:
            yield "bad" if name == "entropyos" else "warn", f"{name}.efi holds kernel {i['kernel']}, which is not installed any more", build
        elif not i["entry"]:
            yield "warn", f"the firmware's list has no entry for {name}.efi", "sudo entropy-uki register"


def firewall():
    if not have("ufw"):
        yield "warn", "there is no firewall", "sudo pacman -S ufw && sudo systemctl enable --now ufw && sudo ufw enable"
    elif settings("/etc/ufw/ufw.conf").get("ENABLED", "no").lower() != "yes":
        yield "bad", "the firewall is off", "sudo ufw enable"
    elif call("systemctl", "is-active", "ufw", check=False).stdout.strip() != "active":
        yield "bad", "the firewall is set up and did not start", "sudo systemctl enable --now ufw"


def checkpoints():
    for scope, what in (("home", "your home"), ("system", "the system")):
        path = {"home": "/home", "system": "/"}[scope]
        if not points.base(scope):
            if scope == "system" or os.path.ismount(path):
                fine = call("stat", "-f", "-c", "%T", path, check=False).stdout.strip() == "btrfs"
                yield "bad", f"there are no checkpoints of {what}", "sudo systemctl restart entropy-checkpoints" if fine else f"{path} is not on btrfs: only a new installation changes that"
    if not (points.base("home") or points.base("system")):
        return
    try:
        over = [x for x in points.excess(points.every(), points.limits())]
    except ui.Stop as e:
        yield "bad", str(e), e.hint
        return
    lim = points.limits()
    if points.used() > lim["home_gib"] * GIB * 1.1:
        yield "warn", f"checkpoints hold {ui.size(points.used())}, more than the {lim['home_gib']} GB you allow", "sudo entropy reverse prune   or a higher HOME_GIB in /etc/entropy/checkpoints.conf"
    elif len(over) > 15:
        yield "warn", f"{len(over)} checkpoints are past their time and still here", "sudo entropy reverse prune"
    if call("systemctl", "is-active", "entropy-prune.timer", check=False).stdout.strip() != "active":
        yield "warn", "nothing deletes old checkpoints", "sudo systemctl enable --now entropy-prune.timer"


def look():
    """Packaged files that the overlay hook left as they are because they are newer than ours, by the same rules as the hook."""
    from filecmp import cmp
    from hashlib import sha256
    made_for = set(read(LAID).splitlines())      # what the hook put there itself counts as known
    for name in sorted(os.listdir(SUMS)) if os.path.isdir(SUMS) else []:
        made_for |= {line.strip() for line in read(f"{SUMS}/{name}").splitlines() if "  /" in line}
    kept, late = set(), set()
    for d, _, files in os.walk(OVERLAY):
        for f in files:
            ours = os.path.join(d, f)
            theirs = ours[len(OVERLAY):]
            try:
                if cmp(ours, theirs, shallow=False):
                    continue
                with open(theirs, "rb") as h:
                    known = f"{sha256(h.read()).hexdigest()}  {theirs}" in made_for
            except OSError:
                known = True
            (late if known else kept).add(theirs)
    kept, late = sorted(kept), sorted(late)
    if kept:
        yield "warn", f"the desktop changed something that Entropy restyles, so {ui.count(len(kept), 'file is', 'files are')} not restyled: {', '.join(kept[:4])}{' and more' if len(kept) > 4 else ''}", "entropy update   brings a restyled one when there is one; until then only the look differs"
    if late:
        yield "warn", f"{ui.count(len(late), 'restyled file is', 'restyled files are')} not in place: {', '.join(late[:4])}{' and more' if len(late) > 4 else ''}", "sudo /usr/lib/entropy/overlay"


def desktop():
    home, move = os.path.expanduser("~"), "/usr/lib/entropy/entropy-move-home"
    if any(os.path.isdir(d) and not os.path.islink(d) for d in (f"{home}/.config/omarchy", f"{home}/.local/state/omarchy")) and not os.path.exists("/etc/tmpfiles.d/entropy-bridge.conf"):
        yield "warn", "settings in your home still have their names from before", f"{move}   moves them; {move} --report   says what did not go"
    if not os.environ.get("HYPRLAND_INSTANCE_SIGNATURE") or not have("hyprctl"):
        return
    p = call("hyprctl", "configerrors", check=False, timeout=5)
    words = [x.strip() for x in p.stdout.splitlines() if x.strip()]
    if p.returncode == 0 and words and words[0].lower() not in ("no errors", "ok"):
        yield "bad", f"Hyprland found a mistake in its settings: {ui.cut(words[0], 200)}", "hyprctl configerrors   shows all of them; Hyprland --verify-config checks before a reload"


def disks():
    if os.geteuid() != 0 or call("stat", "-f", "-c", "%T", "/", check=False).stdout.strip() != "btrfs":
        return
    bad = [x for x in call("btrfs", "device", "stats", "/", check=False).stdout.splitlines() if x and not x.endswith(" 0")]
    if bad:
        yield "bad", f"the disk returned wrong data: {'; '.join(' '.join(x.split()) for x in bad)}", "sudo btrfs scrub start /   finds what is damaged; copy what matters to another disk"


CHECKS = {"Services": services, "Memory": memory, "Space": space, "Kernel and driver": driver, "Packages": packages, "Settings files": configs, "Restart": which, "Start-up": startup,
          "Firewall": firewall, "Checkpoints": checkpoints, "Look": look, "Desktop": desktop, "Disk": disks}
QUICK = ("Restart", "Services", "Space", "Kernel and driver", "Packages", "Settings files", "Checkpoints")


def look_at(names=tuple(CHECKS)):
    """[(name, [(level, what, fix)])]. A check that breaks says so instead of hiding the others."""
    from concurrent.futures import ThreadPoolExecutor

    def one(name):
        try:
            return name, list(CHECKS[name]())
        except (OSError, ui.Stop, ValueError, KeyError) as e:
            return name, [("warn", f"This could not be checked: {e}", getattr(e, "hint", "") or "entropy doctor   again; if it stays, that is a mistake in entropy itself")]
    with ThreadPoolExecutor(8) as pool:                 # nearly all of it is waiting for other programs, longest for the first
        asked = {name: pool.submit(one, name) for name in sorted(names, key=lambda name: name != "Start-up")}
        return [asked[name].result() for name in names]


def as_json(found):
    return {"ok": not any(level != "skip" for _, f in found for level, _, _ in f),
            "checks": [{"name": n, "findings": [{"level": a, "what": b, "fix": x} for a, b, x in f]} for n, f in found]}


def show(findings, check=""):
    """One line of the log for each: its state, what is wrong, and under it what fixes it."""
    for level, what, fix in findings:
        kind = level if level in ("bad", "warn", "skip") else "skip"
        ui.log(kind, f"{check}{': ' if check else ''}{ui.clean(what)}")
        if fix:
            ui.dim(fix)


def run(args):
    opts, rest = ui.options(USAGE, args)
    if rest:
        raise ui.Stop("entropy doctor takes no names", "it looks at everything", 2)
    if not opts.get("json"):
        ui.head("entropy doctor")
    found = look_at()
    wrong = sum(level != "skip" for _, f in found for level, _, _ in f)
    if opts.get("json"):
        ui.out_json(as_json(found))
        return int(bool(wrong))
    # What is fine goes by first, so what is not stands at the end, where the eye stops.
    for name, findings in sorted(found, key=lambda x: bool(x[1])):
        if findings:
            show(findings, name.lower())
        else:
            ui.done(name.lower())
    print()
    print(c("pale", f"{ui.count(wrong, 'thing needs', 'things need')} attention") if wrong else "all fine")
    return int(bool(wrong))
