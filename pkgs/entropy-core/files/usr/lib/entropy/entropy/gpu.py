"""The graphics card, as `entropy gpu` and `entropy status` show it.

The warden's program (entropyd) does the work, whether or not its service runs: this asks it and puts what it
says into words. Its variables for tests (ENTROPY_FAKE_GPU and the rest) are read there.
"""
import json
import os

PROC = os.environ.get("ENTROPY_PROC", "/proc")
WARDEN = os.path.join(os.path.dirname(os.path.dirname(os.path.realpath(__file__))), "entropyd")


def runtime(*parts):
    base = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    return os.path.join(base, "entropy", *parts)


def read_json(path, default=None):
    """The object in PATH, or DEFAULT when it is missing, unreadable or not the same kind of thing."""
    try:
        with open(path) as f:
            data = json.load(f)
    except (OSError, ValueError):
        return default
    return data if default is None or isinstance(data, type(default)) else default


def stat(pid):
    """Is the process there, and not a zombie?"""
    try:
        with open(f"{PROC}/{pid}/stat", "rb") as f:
            s = f.read()
    except OSError:
        return False
    return s[s.rfind(b")") + 2:][:1] not in (b"Z", b"X", b"")


def number(value):
    return int(value) if isinstance(value, (int, float)) and -1e12 < value < 1e12 else 0


def listed(value):
    return value if isinstance(value, list) else []


class Refused(OSError):
    def __init__(self, kind, text):
        super().__init__(text)
        self.kind, self.strerror = kind, text


def ask(what, *names):
    """`entropyd WHAT --json`: its answer. Refused (an OSError) when it has none to give."""
    import subprocess
    r = subprocess.run([WARDEN, what, "--json", *names], stdout=subprocess.PIPE)
    try:
        out = json.loads(r.stdout)
    except ValueError:
        raise Refused("os", f"{WARDEN} gave no answer (it ended with {r.returncode})") from None
    if "error" in out:
        raise Refused(out["error"], out["text"])
    return out


def gib(mib):
    return f"{mib / 1024:.1f} GB"


USAGE = """entropy gpu [free [ID...] | restore [ID...]] [--json]

  free [ID...]     ask models to let go of the card (all that can, or those named)
  restore [ID...]  bring back what was parked
  --json           print JSON for programs
  -h, --help       show this help

games and apps are listed, never closed. The IDs are in entropy gpu --json.
"""


def show(state):
    from . import ui
    if not state["present"]:
        print("no NVIDIA card answers. If there is one, nvidia-smi says why.")
        return
    ui.head(ui.clean(state["name"]))
    share = state["used"] / max(1, state["total"])
    print(f"{ui.PAD}memory {ui.meter(share)} {ui.c('pale', format(state['used'] / 1024, '.1f'))} of {gib(state['total'])}")
    print(ui.c("dim", f"{ui.PAD}busy {state['util']}%   {state['temp']} °C   {state['watts']} of {state['limit']} W"))
    rows = [[ui.cut(h["label"], 24), ui.c("dim", ui.clean(h["kind"])), ui.c("pale", gib(h["mib"])),
             "can be freed" if h["freeable"] else ""] for h in state["holders"]]
    print()
    ui.head("holding it")
    ui.table(rows, right=(2,), indent=ui.PAD)
    if not rows:
        ui.note("nothing is using it")
    if state["game"]["running"]:
        print(f"{ui.mark('busy')} game running: {ui.c('pale', ui.clean(state['game']['label']))}")
    if state["parked"]:
        ui.keys(("entropy gpu restore", "brings back " + ", ".join(map(ui.clean, state["parked"]))))
    elif any(h["freeable"] for h in state["holders"]):
        ui.keys(("entropy gpu free", "asks them to let go"))


def run(args):
    from . import ui
    found, rest = ui.options(USAGE, args)
    action, ids = (rest[0], rest[1:]) if rest else ("show", [])
    if action not in ("show", "free", "restore"):
        raise ui.Stop(f"entropy gpu cannot '{action}'", "entropy gpu --help lists what it can do", 2)
    try:
        out = ask("gpu") if action == "show" else ask(action, *ids)
    except OSError as e:
        kind = getattr(e, "kind", "os")
        if kind == "unknown":
            raise ui.Stop(e.strerror, "entropy gpu shows what is on the card", 2) from None
        if kind == "nocard":
            raise ui.Stop("no NVIDIA card answers, so there is nothing to free", "nvidia-smi says why") from None
        raise ui.Stop(f"could not use {runtime()}: {e.strerror or e}", "run it from your desktop session") from None
    if action == "show":
        ui.out_json(out) if found.get("json") else show(out)
        return 0
    status = 0 if all(r["ok"] for r in out["results"]) else 1
    if found.get("json"):
        ui.out_json(out)
        return status
    for r in out["results"]:
        if r["ok"]:
            what = f"let go of {gib(r['mib'])}. " if action == "free" else ""
            ui.done(f"{r['label']}: {what}{r['message']}".rstrip(" :"))
        else:
            ui.warn(f"{r['label']}: {r['message']}")
    if not out["results"]:
        print("nothing here can be asked to let go. Close games and apps yourself." if action == "free"
              else "nothing is parked.")
    elif action == "free" and any(r["ok"] for r in out["results"]):
        print(f"freed {gib(out['freed_mib'])}.")
    return status
