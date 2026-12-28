"""How the entropy command talks: colors, tables, questions, options and errors."""
import contextlib
import os
import re
import signal
import sys

# The red start-up log (docs/look.md): red text, pale values, dim notes, black on red for a title. The terminal's
# theme holds the colors, so these are its own numbers: plain text is its foreground.
INK = {"pale": "37", "dim": "90", "bad": "31", "focus": "30;47", "title": "38;2;4;2;2;48;2;224;20;20"}


def _title():
    """A title's box in the theme's colors, which entropy-theme leaves for scripts."""
    try:
        with open(os.path.expanduser("~/.local/state/entropy/look/palette"), encoding="utf-8") as f:
            v = dict(line.strip().split("=", 1) for line in f if "=" in line)
        return ";".join(("38;2", *(str(b) for b in bytes.fromhex(v["hot-text"][1:])), "48;2", *(str(b) for b in bytes.fromhex(v["hot"][1:]))))
    except (OSError, KeyError, ValueError):
        return INK["title"]


INK["title"] = _title()
MARKS = {"ok": ("[  OK  ]", ""), "bad": ("[FAILED]", "pale"), "warn": ("[ WARN ]", "pale"), "skip": ("[ SKIP ]", "dim"), "busy": ("[ **** ]", "bad")}
PAD = " " * 9                                                               # what has no state stands where the text does


def _depth(stream):
    if os.environ.get("CLICOLOR_FORCE", "0") != "0" and "NO_COLOR" not in os.environ:
        return 1
    return 0 if "NO_COLOR" in os.environ or os.environ.get("TERM") == "dumb" or not stream.isatty() else 1


DEPTH = {1: _depth(sys.stdout), 2: _depth(sys.stderr)}


def c(name, text, fd=1):
    if not DEPTH[fd] or name not in INK:
        return str(text)
    return f"\033[{INK[name]}m{text}\033[0m"


def mark(kind, fd=1):
    text, ink = MARKS[kind]
    return c(ink, text, fd)


def meter(share, cells=20):
    full = max(0, min(cells, int(share * cells + 0.5)))
    return "[" + (c("pale", "#" * full) if full else "") + (c("dim", "-" * (cells - full)) if full < cells else "") + "]"


def title(name, after=""):
    name = f" {name} " if DEPTH[1] else name
    print(c("title", name) + (f"  {c('dim', after)}" if after else ""))


def head(text):
    print(f"$ {text}", flush=True)


def keys(*pairs):
    """The foot of a screen: what one can type next."""
    print("\n" + "\n".join(f"{PAD}{c('pale', what)}{' ' * max(1, 30 - len(what))}{c('dim', does)}" for what, does in pairs))


class Stop(Exception):
    """An error the person should read: what happened, and what to do next."""
    def __init__(self, text, hint="", code=1):
        super().__init__(text)
        self.hint, self.code = hint, code


def under(text, fd=1):
    """TEXT in the column after the state, folded there when a terminal is too narrow for it."""
    wide = 0
    if (sys.stdout if fd == 1 else sys.stderr).isatty():
        from shutil import get_terminal_size
        wide = get_terminal_size((100, 24)).columns - len(PAD)
    if wide < 20 or width(text) <= wide:
        return [PAD + text]
    from textwrap import wrap
    return [PAD + x for x in wrap(text, wide, break_long_words=False, break_on_hyphens=False)]


def log(kind, text, fd=1):
    """One line of the log: its state, then what there is to say."""
    first, *rest = under(text, fd)
    print(f"{mark(kind, fd)} {first[len(PAD):]}", *rest, sep="\n", file=sys.stdout if fd == 1 else sys.stderr, flush=True)


def dim(text, fd=1):
    print(*(c("dim", x, fd) for x in under(text, fd)), sep="\n", file=sys.stdout if fd == 1 else sys.stderr, flush=True)


def complain(e):
    log("bad", str(e), 2)
    for line in filter(None, str(e.hint).split("\n")):
        dim(line, 2)


def step(text):
    """Something starting, as the start-up log says it."""
    print(PAD + text, flush=True)


def done(text):
    log("ok", text)


def note(text):
    dim(text)


def warn(text):
    log("warn", text, 2)


def progress(text):
    """One line that replaces itself; nothing when nobody watches."""
    try:
        if sys.stderr.isatty():
            sys.stderr.write(f"\r\033[K{c('dim', PAD + text, 2) if text else ''}")
            sys.stderr.flush()
    except OSError:
        pass                                        # the terminal is gone; the work goes on


@contextlib.contextmanager
def signals(handler, *numbers):
    old = {n: signal.signal(n, handler) for n in numbers}
    try:
        yield
    finally:
        for n, was in old.items():
            signal.signal(n, was)


@contextlib.contextmanager
def stoppable():
    """Work that may be stopped, and then says how far it got: Ctrl-C and a kill end it alike. A closed window does
    not: the work goes on to its end."""
    def stop(number, frame):
        raise KeyboardInterrupt
    with signals(stop, signal.SIGINT, signal.SIGTERM), signals(lambda *_: None, signal.SIGHUP):
        yield


@contextlib.contextmanager
def unbroken(log=os.devnull):
    """A step that must not stop halfway. Ctrl-C, a kill and a closed window wait for its end; after the window is
    closed, what would have been printed goes to LOG. Programs started meanwhile need a session of their own."""
    def wait(number, frame):
        try:
            if number == signal.SIGHUP:
                fd = os.open(log, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o644)
                os.dup2(fd, 1)
                os.dup2(fd, 2)
            os.write(2, b"\n  This step finishes first: stopping in the middle of it would break the system.\n")
        except OSError:
            pass
    with signals(wait, signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        yield


def out_json(data):
    import json
    print(json.dumps(data))         # ASCII only: file names may hold bytes no encoding knows


def clean(text):
    """A file name safe to print: control characters shown as escapes."""
    return re.sub(r"[\x00-\x1f\x7f-\x9f\udc80-\udcff]", lambda m: m[0].encode("unicode_escape").decode(), str(text))


def width(text):
    text = re.sub(r"\033\[[0-9;]*m", "", text)
    if text.isascii():
        return len(text)
    from unicodedata import combining, east_asian_width
    return sum(0 if combining(ch) else 2 if east_asian_width(ch) in "WF" else 1 for ch in text)


def cut(text, limit):
    text = clean(text)
    if width(text) <= limit:
        return text
    while text and width(text) > limit - 1:
        text = text[:-1]
    return text + "…"


def align(rows, right=(), indent=""):
    """Rows of cells as lines whose columns line up."""
    rows = [[str(x) for x in r] for r in rows]
    if not rows:
        return []
    wide = [max(width(r[i]) for r in rows) for i in range(len(rows[0]))]
    pad = lambda i, x: " " * (wide[i] - width(x))
    return [(indent + "  ".join(pad(i, x) + x if i in right else x + pad(i, x) for i, x in enumerate(r))).rstrip() for r in rows]


def table(rows, right=(), indent=""):
    for line in align(rows, right, indent):
        print(line)


def size(n):
    n = float(n)
    for unit in ("B", "KB", "MB"):
        if n < 1000:
            return f"{n:.0f} {unit}"
        n /= 1024
    return f"{n:.1f} GB" if n < 1000 else f"{n / 1024:.1f} TB"


def count(n, one, many=None):
    return f"{n:,} {one if n == 1 else many or one + 's'}"


def ago(t, now=None):
    import time
    s = max(0, int((now or time.time()) - t))
    if s < 60:
        return "just now"
    for div, unit in ((60, "min"), (3600, "h"), (86400, "day")):
        if s < {"min": 3600, "h": 86400, "day": 1 << 62}[unit]:
            n = s // div
            return f"{n} {unit}{'s' if unit == 'day' and n > 1 else ''} ago"


def when(t):
    import time
    a, b = time.localtime(t), time.localtime()
    if a[:3] == b[:3]:
        return time.strftime("today %H:%M", a)
    return time.strftime("%b %e %H:%M" if a[0] == b[0] else "%Y-%m-%d", a)


# ---- questions ---------------------------------------------------------------------------------------------

def tty():
    return sys.stdin.isatty() and sys.stdout.isatty()


def _tool(name):
    from .sysu import have, tool
    return tool(name) if have(name) else None


def confirm(question, yes=False, likely=False):
    """True when the person says yes. Without a terminal only --yes counts."""
    if yes:
        return True
    if not tty():
        raise Stop("this needs an answer and there is no terminal to ask in", "add --yes if you are sure", 2)
    if gum := _tool("gum"):
        import subprocess
        style = [f"--{part}={value}" for part, value in (("prompt.foreground", "7"), ("selected.background", "7"), ("selected.foreground", "0"),
                 ("unselected.background", "0"), ("unselected.foreground", "9"))]
        code = subprocess.run([gum, "confirm", "--show-help=false", f"--default={str(likely).lower()}", "--affirmative=yes", "--negative=no", "--padding=0 0 0 8", *style, question]).returncode
        if code > 1:
            raise KeyboardInterrupt
        return code == 0
    return input(f"{question} [y/N] ").strip().lower() in ("y", "yes")


def choose(lines, header="", preview=None, keys=None):
    """The number of the line the person picked, or None. PREVIEW is a command; {2} in it is the line's own key."""
    import subprocess
    if not (fzf := _tool("fzf")):
        for i, line in enumerate(lines, 1):
            print(f"{i:>3}  {line}")
        n = input(f"{header or 'Which one'} (number, empty to leave): ").strip()
        return int(n) - 1 if n.isdigit() and 0 < int(n) <= len(lines) else None
    # The focus is a pale box with black letters, and nothing has a frame.
    colors = "fg:-1,bg:-1,hl:7,fg+:0,bg+:7,hl+:1,gutter:-1,pointer:7,marker:7,prompt:-1,header:-1,info:8,spinner:1,scrollbar:8,separator:8,border:8"
    cmd = [fzf, "--ansi", "--delimiter=\t", "--with-nth=3..", "--layout=reverse", "--height=80%", "--no-border", "--pointer=>",
           "--info=inline-right", "--gutter= ", "--no-separator", "--header-first", "--no-multi", f"--color={colors}", "--prompt=> "]
    if header:
        cmd += ["--header", f"$ {header}"]
    if preview:
        cmd += ["--preview", preview, "--preview-window=right,50%,wrap,border-left"]
    lines = [re.sub(r"\033\[[0-9;]*m", "", x) for x in lines]        # the row under the cursor is black on pale, all of it
    r = subprocess.run(cmd, input="\n".join(f"{i}\t{k}\t{x}" for i, (k, x) in enumerate(zip(keys or lines, lines))), stdout=subprocess.PIPE, text=True,
                       errors="backslashreplace", env={**os.environ, "SHELL": "/bin/sh"})     # the preview line is not for fish
    return int(r.stdout.split("\t")[0]) if r.returncode == 0 and r.stdout else None


def tick(name, after, groups, foot):
    """One list with boxes to tick, under heads that open and close. A group is {"title", "open", "about": rows -> text, "rows"},
    a row {"on", "fixed", "cells": [name, about, size]}. FOOT says what the ticked ones come to. True for enter, False for leaving."""
    import select
    import termios
    import tty as terminal
    from shutil import get_terminal_size
    keys_ = {"\033[A": "up", "k": "up", "\033[B": "down", "j": "down", "\033[C": "open", "l": "open", "\033[D": "close", "h": "close", " ": "tick", "\t": "fold",
             "\033[5~": "pageup", "\033[6~": "pagedown", "\033[H": "home", "\033[F": "end", "\r": "go", "\n": "go", "\033": "leave", "q": "leave"}
    at = top = 0
    fd, first = sys.stdin.fileno(), max((width(r["cells"][0]) for g in groups for r in g["rows"]), default=0)

    def draw():
        nonlocal at, top
        wide, high = get_terminal_size((100, 24))
        lines = [(g, r) for g in groups for r in (None, *(g["rows"] if g["open"] else ()))]
        room = max(3, high - 6)
        at = max(0, min(at, len(lines) - 1))
        top = max(0, min(max(at - room + 1, min(top, at)), len(lines) - room))
        out = [c("title", f" {name} ") + f"  {c('dim', cut(after, max(8, wide - width(name) - 5)))}", ""]
        side = min(first, max(12, wide // 3))
        for i, (g, r) in enumerate(lines[top:top + room], top):
            if r is None:
                line = [f"$ {g['title']}  ", ("pale", g["about"](g["rows"])), ("dim", "" if g["open"] else "  ...")]
            else:
                a, b, size_ = r["cells"]
                box = "[--]" if r.get("fixed") else "[x] " if r["on"] else "[ ] "
                mid = max(0, wide - side - len(size_) - 14)
                b = cut(b, mid) if mid > 3 else ""
                line = [f"    {box} ", ("pale" if r["on"] else "dim", cut(a, side)), " " * (side - width(cut(a, side)) + 2), ("dim", b), " " * (mid - width(b) + 2), ("" if r["on"] else "dim", size_)]
            plain = "".join(x if isinstance(x, str) else x[1] for x in line)
            out.append(c("focus", cut(plain, wide - 1).ljust(wide - 1)) if i == at else "".join(x if isinstance(x, str) else c(*x) for x in line))
        out += [""] * (room - len(lines[top:top + room])) + ["", PAD + foot(), PAD + "  ".join(f"{c('pale', k)} {c('dim', does)}" for k, does in
                (("space", "take or leave"), ("left right", "close, open"), ("enter", "go on"), ("esc", "leave")))]
        sys.stdout.write("\033[H" + "\n".join(x + "\033[K" for x in out[:high]) + "\033[J")
        sys.stdout.flush()
        return lines, room

    before = termios.tcgetattr(fd)
    try:
        terminal.setcbreak(fd)
        sys.stdout.write("\033[?1049h\033[?25l")
        while True:
            lines, room = draw()
            seen = get_terminal_size()
            while not select.select([fd], [], [], 0.3)[0]:
                if get_terminal_size() != seen:
                    lines, room = draw()
                    seen = get_terminal_size()
            typed = os.read(fd, 64)
            if not typed:
                return False
            for key in re.findall(r"\033(?:[\[O][0-9;]*[A-Za-z~])?|.|\n", typed.decode(errors="ignore"), re.S):
                do, (g, r) = keys_.get(key.replace("\033O", "\033[")), lines[at]
                if do in ("go", "leave"):
                    return do == "go"
                at = {"up": at - 1, "down": at + 1, "pageup": at - room, "pagedown": at + room, "home": 0, "end": len(lines) - 1}.get(do, at)
                if do == "tick":
                    can = [x for x in ([r] if r else g["rows"]) if not x.get("fixed")]
                    on = not all(x["on"] for x in can)
                    for x in can:
                        x["on"] = on
                    at += bool(r)
                elif do in ("open", "close", "fold"):
                    g["open"] = not g["open"] if do == "fold" else do == "open"
                    lines = [(h, q) for h in groups for q in (None, *(h["rows"] if h["open"] else ()))]
                    if r and not g["open"]:
                        at = next(i for i, (h, q) in enumerate(lines) if h is g)
                at = max(0, min(at, len(lines) - 1))
    finally:
        sys.stdout.write("\033[?25h\033[?1049l")
        sys.stdout.flush()
        termios.tcsetattr(fd, termios.TCSADRAIN, before)


# ---- options -----------------------------------------------------------------------------------------------

def options(usage, args):
    """Read ARGS by the lines of USAGE that start with an option: `  -y, --yes`, `  --to ID`. Prints USAGE for --help.
    Returns ({"yes": True, "to": "x"}, [everything else])."""
    known, values = {"-h": "help", "--help": "help"}, set()
    for m in re.finditer(r"^ +(?:(-\w), )?(--[\w-]+)(?: ([A-Z]+))?(?:  |$)", usage, re.M):
        name = m[2][2:]
        known.update({k: name for k in (m[1], m[2]) if k})
        if m[3]:
            values.add(name)
    found, rest, args = {}, [], list(args)
    while args:
        a = args.pop(0)
        if a == "--":
            rest += args
            break
        if not a.startswith("-") or a == "-":
            rest.append(a)
            continue
        flag, eq, value = a.partition("=")
        name = known.get(flag)
        if name == "help":
            show_usage(usage)
            sys.exit(0)
        if name is None or (eq and name not in values):
            raise Stop(f"unknown option {a}", usage.strip().split("\n")[0] + " --help lists them", 2)
        if name in values:
            if not eq and not args:
                raise Stop(f"{flag} needs a value", usage.strip().split("\n")[0] + " --help lists what it takes", 2)
            found[name] = value if eq else args.pop(0)
        else:
            found[name] = True
    return found, rest


def show_usage(usage):
    first, _, rest = usage.strip("\n").partition("\n")
    print(f"$ {c('pale', first)}")
    print(re.sub(r"^( +)((?:-\w, )?--[\w-]+(?: [A-Z]+)?|[a-z]+(?: \[?[A-Z.]+\]?)*)(?=  )", lambda m: m[1] + c("pale", m[2]), rest, flags=re.M))
