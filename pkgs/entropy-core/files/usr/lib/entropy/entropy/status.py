"""entropy status: one screen, quickly. It asks nothing that takes long; entropy doctor does."""
import os
import time

from . import gpu, points, ui
from .doctor import QUICK, look_at, show, updated
from .sysu import read, settings
from .ui import c

USAGE = """entropy status
one screen: the system, the graphics card, coding agents, checkpoints, and what needs attention.

      --json       print JSON for programs
  -h, --help       this text
"""


def run(args):
    opts, rest = ui.options(USAGE, args)
    if rest:
        raise ui.Stop("entropy status takes no names", "entropy help   lists the commands", 2)
    from concurrent.futures import ThreadPoolExecutor
    with ThreadPoolExecutor(2) as pool:
        problems = pool.submit(look_at, QUICK)
        parts = [system(), card(), agents(), marks()]
        found = [x for _, f in problems.result() for x in f if x[0] != "skip"]
    if opts.get("json"):
        return ui.out_json({"system": parts[0], "gpu": parts[1], "agents": parts[2], "checkpoints": parts[3],
                            "attention": [{"level": a, "what": b, "fix": x} for a, b, x in found]})
    paint(*parts, found)


# ---- what there is to say -------------------------------------------------------------------------------------

def system():
    names, s = settings("/etc/os-release"), os.statvfs("/")
    return {"name": names.get("NAME", "Linux"), "version": names.get("VERSION_ID", ""), "kernel": os.uname().release, "host": os.uname().nodename,
            "up": int(float(read("/proc/uptime", "0").split()[0])), "updated": updated(),
            "free": s.f_bavail * s.f_frsize, "size": s.f_blocks * s.f_frsize}


def card():
    """What the warden last wrote, or a look of our own when it does not run."""
    try:
        return gpu.ask("gpu", "--last")
    except OSError:
        return {"present": False}


def agents():
    out = []
    for s in gpu.listed(gpu.read_json(gpu.runtime("agents.json"), {}).get("sessions")):
        if isinstance(s, dict) and isinstance(s.get("pid"), int) and gpu.stat(s["pid"]):
            out.append({**s, "tool": str(s.get("tool") or "agent"), "project": str(s.get("project") or ""), "state": str(s.get("state") or "idle"),
                        "since": gpu.number(s.get("since"))})
    return out


def marks():
    try:
        found = points.every()
    except ui.Stop as e:
        return {"count": 0, "trouble": str(e)}
    last = found[0] if found else None
    return {"count": len(found), "home": sum(p["scope"] == "home" for p in found), "last": last, "used": points.used(), "limit": points.limits()["home_gib"] << 30}


# ---- how it looks -----------------------------------------------------------------------------------------------

def span(seconds):
    d, h, m = seconds // 86400, seconds % 86400 // 3600, seconds % 3600 // 60
    return f"{d}d {h}h" if d else f"{h}h {m:02}m" if h else f"{m}m"


def paint(sys_, gpu_, agents_, marks_, found):
    from shutil import get_terminal_size
    wide = min(110, max(50, get_terminal_size((100, 24)).columns))
    say = lambda name, text: print(f"{ui.PAD}{name:<13}{text}")
    ui.title(sys_["name"], f"{sys_['version']}  {sys_['host']}".strip())
    print()
    ui.head("system")
    say("kernel", f"{c('pale', sys_['kernel'])}  {c('dim', 'up ' + span(sys_['up']) + (', updated ' + ui.ago(sys_['updated']) if sys_['updated'] else ''))}")
    used = 1 - sys_["free"] / sys_["size"] if sys_["size"] else 0
    say("disk", f"{ui.meter(used)} {c('pale', ui.size(sys_['free']))} free")
    if gpu_.get("present"):
        share = gpu_["used"] / max(1, gpu_["total"])
        say("card", f"{ui.meter(share)} {c('pale', format(gpu_['used'] / 1024, '.1f'))} of {gpu_['total'] / 1024:.1f} GB  {c('dim', ui.clean(gpu_['name']) + ', ' + str(gpu_['temp']) + ' °C')}")
        big = [h for h in gpu_.get("holders", []) if h["mib"] >= 100 and h["kind"] != "desktop"][:4]
        if big:
            say("", c("dim", "held by ") + ", ".join(f"{ui.cut(h['label'], 24)} {h['mib'] / 1024:.1f}" for h in big))
        if gpu_.get("game", {}).get("running"):
            say("game", f"{c('pale', ui.cut(gpu_['game']['label'] or 'a game', 40))} is running")
    if marks_["count"]:
        last = marks_["last"]
        say("checkpoints", f"{c('pale', marks_['count'])}, the last one {ui.ago(last['time'])}  {c('dim', ui.cut(last['reason'], wide - 56))}")
        if marks_["used"] > 1 << 30:
            say("", c("dim", f"holding {ui.size(marks_['used'])} of {ui.size(marks_['limit'])}"))
    else:
        say("checkpoints", c("dim", "none yet"))
    if agents_:
        print()
        ui.head("agents")
    for a in agents_[:6]:
        waits = a["state"] == "waiting"
        state = ui.mark("busy") if a["state"] == "working" else c("pale", "[ WAIT ]") if waits else c("dim", "[ IDLE ]")
        since = " " + span(max(0, int(time.time() - a["since"]))) if a.get("since") else ""
        print(f"{state} {ui.cut(a['project'] or a['tool'], 28)}  {c('dim', ui.clean(a['tool']))}  {c('pale', 'waits for you') if waits else c('dim', ui.clean(a['state']))}{c('dim', since)}")
    if len(agents_) > 6:
        print(c("dim", f"{ui.PAD}and {len(agents_) - 6} more"))
    print()
    if found:
        ui.head("needs attention")
        show(found)
    else:
        ui.done("nothing needs attention")
