"""The entropy command. Each subcommand is a module here with run(args) -> exit status. Every other word goes to the
desktop's own script of that name, so that one command does everything (docs/command.md)."""
import sys

COMMANDS = {
    "status": "one screen: system, card, agents, checkpoints, what needs attention",
    "reverse": "go back in time: a file, a folder or the system",
    "update": "update everything, after a rehearsal on a copy of the system",
    "doctor": "look for problems and say what fixes each one",
    "gpu": "what is on the graphics card, and how to get it back",
    "boot": "start once into another system",
    "login": "sign in by itself at start, or ask for the password",
    "bang": "begin again: the first questions once more",
    "kit": "add or remove a set of tools for one kind of work",
    "adopt": "bring programs and services from the system next to this one",
    "help": "this list",
}

# The words for the desktop that are worth knowing. There are some 700 scripts; a list of all of them helps nobody.
DESKTOP = {
    "theme": "which theme is on, and which there are",
    "theme set NAME": "change the colors of everything",
    "wallpaper next": "the next picture of this theme",
    "night": "night light on or off",
    "bar": "show or hide the bar",
    "gaps": "space around windows, on or off",
    "shot": "take a picture of the screen; shot region, shot window",
    "font set NAME": "the letters of the terminal and the bar",
    "restart shell": "start the bar and the panels again",
    "commands": "every script of the desktop, and what it does",
}

SCRIPTS = "/usr/bin"                    # where entropy-* are; tests put stand-ins elsewhere
SHORT = {"gaps": ["hyprland", "window", "gaps", "toggle"], "night": ["toggle", "nightlight"], "shot": ["capture", "screenshot"]}


def usage():
    from . import ui
    ui.title("entropy", "order is temporary")
    for head, rows, wide in (("commands", COMMANDS, 9), ("the desktop", DESKTOP, 16)):
        print()
        ui.head(head)
        for name, text in rows.items():
            print(f"{ui.PAD}{ui.c('pale', f'{name:<{wide}}')}{text}")
    ui.keys(("entropy COMMAND --help", "explains one of them"), ("entropy", "alone shows the status"))


def script(words):
    """(path, its name in words, arguments) for `entropy WORDS`, or None. The longest name that the words spell wins:
    'theme set X' runs entropy-theme-set X."""
    import os
    first, rest = words[0], list(words[1:])
    if first == "wallpaper":
        words = ["theme", "bg", *rest]
    elif first == "bar" and rest[:1] in ([], ["on"], ["off"], ["toggle"]):
        words = ["toggle", "bar", *rest]
    elif first == "night":
        words = [*SHORT[first], *({"on": "--on", "off": "--off", "status": "--status"}.get(x, x) for x in rest)]
    elif first == "shot":
        words = [*SHORT[first], *("windows" if x == "window" else x for x in rest)]
    elif first in SHORT:
        words = [*SHORT[first], *rest]
    elif first in ("logout", "reboot", "shutdown"):
        words = ["system", *words]
    plain = 0                           # how many words in front can be part of a file's name
    while plain < len(words) and words[plain].replace("-", "").isalnum() and words[plain].isascii() and words[plain] == words[plain].lower():
        plain += 1
    if words[1:2] == ["set"] and words[0] in ("theme", "font"):
        plain = min(plain, 2)           # what follows is a name, even of a theme called like a part of theme-set
    for n in range(plain, 0, -1):
        name = "entropy-" + "-".join(words[:n])
        path = f"{SCRIPTS}/{name}"
        if os.path.isfile(path) and os.access(path, os.X_OK) and not program(path):
            return path, name, words[n:]
    return known_as(words)


def program(path):
    """The programs of ours that stand behind the scripts have names of the same kind, as links to where they lie. They are no commands."""
    import os
    return os.path.islink(path) and os.readlink(path).startswith("../lib/entropy/")


def known_as(words):
    """The same by other words than those in the file's name, which a script says in its first lines: `entropy screenshot`."""
    import os
    best, most = None, 0
    for name in sorted(os.listdir(SCRIPTS)):
        path = f"{SCRIPTS}/{name}"
        if not name.startswith("entropy-") or not os.path.isfile(path) or not os.access(path, os.X_OK) or program(path):
            continue
        said, names = {}, []
        with open(path, encoding="utf-8", errors="replace") as f:
            for i in range(80):
                line = f.readline(1 << 16).strip()
                if line and not line.startswith("#"):
                    break
                if (word := line[1:].strip()).startswith("entropy:") and "=" in word:
                    key, _, value = word[len("entropy:"):].partition("=")
                    said[key] = value
        first, _, rest = name[len("entropy-"):].partition("-")
        names = [x.strip() for x in said.get("aliases", said.get("alias", "")).split("|")]
        names.append(f"entropy {said.get('group', first)} {said.get('name', rest.replace('-', ' '))}".strip())
        for n in range(len(words), most, -1):
            if "entropy " + " ".join(words[:n]) in names:
                best, most = (path, name, words[n:]), n
                break
    return best


def explain(found, typed):
    """What a script says about itself in its first lines. Scripts that do not know --help would just run."""
    path, _, _ = found
    said = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for _ in range(30):
            line = f.readline(1000)
            if line.startswith("# entropy:") and "=" in line:
                key, _, value = line[len("# entropy:"):].rstrip("\n").partition("=")
                said.setdefault(key, value)
    print(" ".join(["entropy", *typed, said.get("args", "")]).rstrip())
    print(said.get("summary", "a script of the desktop without a description").replace("the Entropy ", "the "))


def group(words):
    """The words that can follow these, for a name that only begins one."""
    import os
    prefix = "entropy-" + "".join(f"{w}-" for w in words)
    return sorted({n[len(prefix):] for n in os.listdir(SCRIPTS) if n.startswith(prefix) and not program(f"{SCRIPTS}/{n}")})


def environment():
    """The scripts find their files through ENTROPY_PATH, which only the desktop's session sets: without it, on a console
    or over ssh, the list of themes holds the person's own and nothing else."""
    import os
    from .sysu import ENTROPY
    if not os.environ.get("ENTROPY_PATH"):
        os.environ["ENTROPY_PATH"] = str(ENTROPY)


def themes():
    """`entropy theme`: which theme is on and which there are."""
    import os
    import subprocess
    from . import ui
    try:
        with open(os.path.expanduser("~/.local/state/entropy/current/theme.name"), encoding="utf-8") as f:
            on = f.read(200).strip()
    except OSError:
        on = ""
    try:
        listed = subprocess.run([f"{SCRIPTS}/entropy-theme-list"], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.TimeoutExpired):
        listed = ""
    names = [ui.clean(x) for x in listed.splitlines() if x]
    if not names:
        raise ui.Stop("the list of themes did not come", "entropy theme list   says why")
    ui.head("themes")
    for name in names:
        is_on = name.lower().replace(" ", "-") == on
        print(f"{ui.PAD}{ui.c('pale', name)}  {ui.c('dim', 'on')}" if is_on else f"{ui.PAD}{name}")
    ui.keys(("entropy theme set NAME", "changes it"), ("entropy wallpaper next", "the next picture"))
    return 0


def wallpaper():
    """`entropy wallpaper`: which picture it is."""
    import subprocess
    from . import ui
    try:
        on = subprocess.run([f"{SCRIPTS}/entropy-theme-bg-current"], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=10).stdout
    except (OSError, subprocess.TimeoutExpired):
        on = ""
    print(f"{ui.PAD}{ui.c('pale', ui.clean(on.strip()) or 'unknown')}")
    ui.keys(("entropy wallpaper next", "the next picture of this theme"), ("entropy wallpaper set FILE", "a picture of your own"))
    return 0


def desktop(words):
    """A word that is none of our commands."""
    import os
    from . import ui
    environment()
    helping = any(x in ("-h", "--help") for x in words)
    words = [x for x in words if x not in ("-h", "--help")] if helping else words
    if not words:
        return usage() or 0                 # entropy help --help
    if words in (["theme"], ["wallpaper"]):
        if not helping:
            return themes() if words == ["theme"] else wallpaper()
        ui.keys(*((f"entropy {name}", text) for name, text in DESKTOP.items() if name.split()[0] == words[0]),
                *([("entropy wallpaper set FILE", "a picture of your own")] if words == ["wallpaper"] else []))
        return 0
    found = script(words)
    if found:
        path, name, args = found
        if helping:
            explain(found, words[:len(words) - len(args)])
            return 0
        sys.stdout.flush()
        # Python ignores these two signals and a program it becomes would inherit that: a script's `yes | head` would
        # then complain or never end.
        import signal
        signal.signal(signal.SIGPIPE, signal.SIG_DFL)
        signal.signal(signal.SIGXFSZ, signal.SIG_DFL)
        os.execv(path, [name, *args])
    more = group(words) if all(w.replace("-", "").isalnum() for w in words) else []
    if more:
        print(f"entropy {' '.join(words)}  {ui.c('dim', ' | '.join(more))}")
        return 0
    raise ui.Stop(f"there is no command '{ui.clean(' '.join(words))}'", "entropy help lists them")


def main(argv):
    if argv[:1] in (["--complete"], ["commands"]):      # the front knows the words
        import os
        try:
            os.execv("/usr/lib/entropy/entropy-command", ["entropy", *argv])
        except OSError:
            sys.exit(0)
    name, args = (argv[0], argv[1:]) if argv else ("status", [])
    if name.startswith("-") and name not in ("-h", "--help"):
        name, args = "status", argv         # entropy --json
    from . import ui
    sys.stdout.reconfigure(errors="backslashreplace")
    try:
        if name in ("help", "-h", "--help"):
            if args and args[0] in COMMANDS and args[0] != "help":
                name, args = args[0], ["--help"]
            elif args and args[0] != "help":
                return sys.exit(desktop([*args, "--help"]))
            else:
                usage()
                return sys.exit(0)
        if name in COMMANDS:                # our own words always win
            import importlib
            code = importlib.import_module(f"entropy.{name}").run(args) or 0
        else:
            code = desktop([name, *args])
        sys.stdout.flush()
    except ui.Stop as e:
        sys.stdout.flush()
        ui.complain(e)
        code = e.code
    except (KeyboardInterrupt, EOFError):
        print("\nstopped.", file=sys.stderr)
        code = 130
    except BrokenPipeError:
        import os
        os.dup2(os.open(os.devnull, os.O_WRONLY), 1)
        code = 0
    except OSError as e:
        import errno
        where = f"{ui.clean(e.filename)}: " if e.filename else ""
        hint = {errno.ENOSPC: "the disk is full: delete something large, or  entropy reverse prune",
                errno.EDQUOT: "the disk quota is used up: delete something large",
                errno.EACCES: "that is not yours to touch: look at who owns it, or run this with sudo",
                errno.EROFS: "that disk is read-only: sudo journalctl -k   says why"}.get(e.errno, "entropy doctor   looks for what is wrong")
        ui.complain(ui.Stop(f"{where}{e.strerror or e}", hint))
        code = 1
    sys.exit(code)
