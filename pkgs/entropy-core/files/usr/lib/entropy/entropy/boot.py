"""entropy boot: start once into another system. The firmware keeps the list of systems; there is no menu of our own."""
import os
import re

from . import ui
from .sysu import as_root, have, loud, tool
from .sysu import run as call
from .ui import Stop, c, note

USAGE = """entropy boot [NAME | default NAME | cancel]
start another system the next time, once. Alone, it lists them.

  NAME             start NAME next, then everything as before
  default NAME     always start NAME from now on
  cancel           the next start is an ordinary one after all

      --now        restart right away
  -y, --yes        do not ask
      --json       print JSON for programs
  -h, --help       this text

names: entropy, lts, rewind, cachyos, windows, fortnite, firmware. The number of an entry works too.
"""
TITLES = {"entropy": "Entropy", "lts": "Entropy with the long-term kernel", "rewind": "Entropy from an earlier checkpoint", "cachyos": "CachyOS",
          "windows": "Windows", "fortnite": "CachyOS set up for Easy Anti-Cheat", "firmware": "the firmware's own settings"}


def entries():
    """The firmware's list: ([{id, label, path, active}] in starting order, current id, next id, order)."""
    if not os.path.isdir("/sys/firmware/efi") and tool("efibootmgr") == "efibootmgr":
        raise Stop("this computer was not started through UEFI, so there is no list of systems to choose from",
                   "choose in its own start menu, often F11 or F12 while it starts")
    out = call("efibootmgr", hint="sudo efibootmgr   may say more").stdout
    found, head = [], {}
    for line in out.splitlines():
        if m := re.match(r"Boot([0-9A-Fa-f]{4})(\*?) ([^\t]*)(?:\t(.*))?$", line):
            path = re.search(r"\\[^\s]*?\.efi", (m[4] or "").replace("/", "\\"), re.I)
            found.append({"id": m[1].upper(), "label": m[3].strip(), "path": path[0].lower() if path else "", "active": bool(m[2])})
        elif m := re.match(r"(BootCurrent|BootNext|BootOrder): (.*)", line):
            head[m[1]] = m[2].strip().upper()
    order = [x for x in head.get("BootOrder", "").split(",") if x]
    found.sort(key=lambda e: order.index(e["id"]) if e["id"] in order else len(order))
    return found, head.get("BootCurrent"), head.get("BootNext"), order


def named(found):
    """{name: entry}. By the file it starts where that says enough, else by its label."""
    rules = {"entropy": lambda e: e["path"].endswith(r"\entropyos\entropyos.efi"), "lts": lambda e: e["path"].endswith(r"\entropyos-lts.efi"),
             "rewind": lambda e: e["path"].endswith(r"\entropyos-rewind.efi"), "windows": lambda e: e["path"].endswith(r"\bootmgfw.efi") or "windows" in e["label"].lower(),
             "fortnite": lambda e: re.search(r"\beac\b|fortnite|anti-?cheat", e["label"], re.I) or "cachyos-eac" in e["path"],
             "cachyos": lambda e: "cachyos" in e["label"].lower() or e["label"].lower().startswith("limine") or e["path"].startswith("\\efi\\limine\\")}
    names, taken = {}, set()
    for name, rule in rules.items():
        for e in found:
            if e["id"] not in taken and rule(e):
                names[name] = e
                taken.add(e["id"])
                break
    return names


def run(args):
    opts, rest = ui.options(USAGE, args)
    if not rest:
        return listing(opts)
    if rest[0] == "default":
        if len(rest) != 2:
            raise Stop("which one should always start?", "entropy boot default NAME", 2)
        return default(opts, rest[1])
    if len(rest) != 1:
        raise Stop("one name at a time", "entropy boot --help", 2)
    return cancel(opts) if rest[0] == "cancel" else once(opts, rest[0])


def find(name, found):
    names = named(found)
    if name in names:
        e = names[name]
    else:
        e = next((e for e in found if e["id"] == name.upper().removeprefix("BOOT").zfill(4)), None)
    if not e:
        if name in TITLES:
            hint = "sudo entropy-uki register   adds it" if name in ("entropy", "lts", "rewind") else "entropy boot   lists what is there"
            raise Stop(f"the firmware has no entry for {TITLES[name]}", hint)
        raise Stop(f"there is no system called {ui.clean(name)}", f"there are: {', '.join([*names, 'firmware'])}", 2)
    return e


def listing(opts):
    found, now, following, order = entries()
    names = {e["id"]: n for n, e in named(found).items()}
    firmware = to_firmware()
    if opts.get("json"):
        return ui.out_json({"entries": [{**e, "name": names.get(e["id"]), "running": e["id"] == now, "next": e["id"] == following and not firmware,
                                         "default": bool(order) and e["id"] == order[0]} for e in found], "firmware_next": firmware})
    rows = []
    for e in found:
        n = names.get(e["id"])
        marks = [w for w, on in (("running", e["id"] == now), ("starts next", e["id"] == following and not firmware), ("default", order[:1] == [e["id"]]), ("off", not e["active"])) if on]
        rows.append([c("pale" if n else "dim", n or e["id"]), ui.cut(TITLES.get(n, e["label"]), 44), c("pale" if "starts next" in marks else "dim", ", ".join(marks))])
    rows.append([c("pale", "firmware"), TITLES["firmware"], c("pale", "starts next") if firmware else ""])
    ui.head("start once into")
    ui.table(rows, indent=ui.PAD)
    ui.keys(("entropy boot NAME", "starts it once"), ("entropy boot NAME --now", "restarts into it"))


def to_firmware():
    return have("bootctl") and call("bootctl", "reboot-to-firmware", check=False).stdout.strip() == "active"


def once(opts, name):
    if name == "firmware":
        title = TITLES[name]
    else:
        e = find(name, entries()[0])
        title = TITLES.get(name, ui.clean(e["label"]))
    if opts.get("now"):
        busy()                                      # before anything is set
        if not ui.confirm(f"restart into {title} now?", opts.get("yes")):
            return 1
    if os.geteuid() != 0:
        # The restart itself belongs to the session, which can close its programs first.
        if code := as_root(["boot", name, *(["--json"] if opts.get("json") else [])]):
            return code
        return restart() if opts.get("now") else 0
    if name == "firmware":
        call("bootctl", "reboot-to-firmware", "true", hint="this firmware does not take the wish: press its key while the computer starts")
    else:
        call("efibootmgr", "-q", "-n", e["id"], hint="the firmware did not take it; its own menu does the same")
        if entries()[2] != e["id"]:
            raise Stop("the firmware did not keep the choice", "its own menu, often F11 or F12 while starting, does the same")
        if to_firmware():
            call("bootctl", "reboot-to-firmware", "false", check=False)
    if opts.get("json"):
        ui.out_json({"next": name})
    else:
        ui.done(f"the next start is {title}, once")
        print(c("dim", ui.PAD + "entropy boot cancel   takes it back"))
    return restart() if opts.get("now") else 0


def busy():
    if os.path.exists("/var/lib/pacman/db.lck"):
        raise Stop("packages are being installed right now", "a restart in the middle of it breaks the system. Wait until it is done")


def restart():
    # The desktop's way closes the windows first and keeps the red log on screen.
    if os.geteuid() != 0 and os.environ.get("HYPRLAND_INSTANCE_SIGNATURE") and have("entropy-system"):
        return loud("entropy-system", "reboot")
    return loud("systemctl", "reboot")


def cancel(opts):
    following = entries()[2]
    firmware = to_firmware()
    if not following and not firmware:
        print("the next start is an ordinary one already.")
        return 0
    if os.geteuid() != 0:
        return as_root(["boot", "cancel"])
    if following:
        call("efibootmgr", "-q", "-N")
    if firmware:
        call("bootctl", "reboot-to-firmware", "false")
    print("the next start is an ordinary one.")


def default(opts, name):
    if name == "firmware":
        raise Stop("the firmware's settings cannot be what always starts", "entropy boot firmware   opens them once", 2)
    found, _, _, order = entries()
    e = find(name, found)
    names = {x["id"]: n for n, x in named(found).items()}
    title = lambda i: TITLES.get(names.get(i)) or next((x["label"] for x in found if x["id"] == i), i)
    new = [e["id"], *(i for i in order if i != e["id"])]
    if order[:1] == new[:1]:
        print(f"{title(e['id'])} is what starts already.")
        return 0
    if os.geteuid() != 0 or not os.environ.get("ENTROPY_ASKED"):
        print("the firmware tries these in turn:")
        for i, x in enumerate(new, 1):
            note(f"{i}. {title(x)}{'   was first' if x == order[0] else ''}" if order else f"{i}. {title(x)}")
        if not ui.confirm(f"start {title(e['id'])} from now on?", opts.get("yes")):
            return 1
    if os.geteuid() != 0:
        os.environ["ENTROPY_ASKED"] = "1"
        return as_root(["boot", "default", name])
    call("efibootmgr", "-q", "-o", ",".join(new), hint="the firmware did not take it; its own settings hold the same list")
    if entries()[3][:1] != new[:1]:
        raise Stop("the firmware did not keep the order", "change it in its own settings: entropy boot firmware --now")
    ui.done(f"{title(e['id'])} starts from now on")
