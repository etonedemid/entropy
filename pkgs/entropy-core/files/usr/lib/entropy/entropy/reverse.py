"""entropy reverse: go back in time."""
import contextlib
import os
import re
import shlex
import sys
import time

from . import points, ui
from .ui import Stop, c

USAGE = """entropy reverse [COMMAND]
go back to a checkpoint. Alone, it shows them on a timeline to pick from. Going back always makes a checkpoint
first, so it can itself be undone.

  list                    checkpoints, newest first
  mark TEXT               make a checkpoint of your home now
  changes ID [PATH]       what changed since a checkpoint
  folder PATH             make a folder as it was: brings back what changed or went, deletes what was added
  file PATH               the same for one file
  system [ID]             make an older system the one that starts next time; in Entropy Rewind without
                          an ID, make the one you are in stay
  undo                    undo the last time you went back; again, and it is redone
  pin ID                  keep a checkpoint until you unpin it
  unpin ID                let it age like the others
  forget ID               delete a checkpoint
  prune                   delete what the limits in /etc/entropy/checkpoints.conf say

      --to ID             the checkpoint to go back to (default: before the last agent session there)
      --dry-run           say what would happen, change nothing
      --system            mark the system instead of your home
      --pin               pin the new checkpoint
      --whole-home        allow a whole home folder; it asks twice
  -y, --yes               do not ask
      --json              print JSON for programs
      --agent NAME        mark: an agent starts here; at most one per project in 10 minutes
      --path DIR          mark: the project it is about (default: the current folder)
      --kind KIND         mark: agent, update, manual, undo or timeline
      --hook              mark: read the folder from an agent's hook on standard input, stay silent
  -h, --help              this text

nested btrfs subvolumes and other disks are in no checkpoint, and going back never touches them.
"""
SHOWN = 12


def run(args):
    opts, rest = ui.options(USAGE, args)
    name, rest = (rest[0], rest[1:]) if rest else ("", [])
    do = {"": timeline, "list": listing, "mark": mark, "changes": changes, "folder": back, "file": back, "system": system, "undo": undo,
          "pin": pin, "unpin": pin, "forget": forget, "prune": prune, "tidy": tidy, "setup": setup}.get(name)
    if not do:
        raise Stop(f"entropy reverse has no command '{name}'", "entropy reverse --help lists them", 2)
    opts["name"] = name
    return do(opts, rest)


def one(rest, what):
    if len(rest) != 1:
        raise Stop(f"say {what}" if not rest else f"one at a time: {what}", "entropy reverse --help", 2)
    return rest[0]


def short(path):
    home = os.path.expanduser("~")
    return "~" + path[len(home):] if path == home or path.startswith(home + "/") else path


def rows(found):
    out = []
    for p in found:
        tint = "pale" if p["kind"] in ("agent", "undo") else "dim"
        out.append([c("dim", p["id"]), ui.when(p["time"]), c(tint, ui.clean(p["kind"])), ui.cut(p["reason"], 64) + (c("pale", "  [pinned]") if p["pinned"] else "")])
    return out


# ---- looking -----------------------------------------------------------------------------------------------

def listing(opts, rest):
    found = points.every()
    lim = points.limits()
    if opts.get("json"):
        return ui.out_json({"checkpoints": found, "limits": {"home_gib": lim["home_gib"], "system_count": lim["system_count"]},
                            "used_gib": round(points.used() / (1 << 30), 2)})
    if not found:
        points.need("home")
        print("no checkpoints yet. One appears when an agent starts, before an update, or with  entropy reverse mark TEXT")
        return
    ui.head("checkpoints")
    ui.table(rows(found), indent=ui.PAD)
    home = [p for p in found if p["scope"] == "home"]
    share = points.used(home) / max(1, lim["home_gib"] << 30)
    print(f"\n{ui.PAD}{ui.meter(share)} {c('pale', ui.size(points.used(home)))} of {lim['home_gib']} GB, {len(home)} of your home; {len(found) - len(home)} of the system")


def differences(point, path, seconds=20):
    """What changed since POINT: inside PATH by comparing folders, everywhere by asking snapper, which reads btrfs's own
    list of differences and is quick however large the home is. Paths come back absolute."""
    if path:
        from .goback import compare
        b = points.base(point["scope"])
        d = compare(os.path.join(points.root_of(point), os.path.relpath(path, b)), path, seconds)
        full = lambda names: [os.path.join(path, n) if n else path for n in names]
        return {"changed": full(d.changed), "deleted": full(d.deleted), "added": full(d.added), "complete": d.complete}
    import re
    ready = os.environ.get("ENTROPY_NOW", "") if point["scope"] == "home" else ""
    now = None if ready.isdigit() else points.mark(point["scope"], "For a comparison", "temp")
    try:
        p = points.run("snapper", "-c", points.CONFIG[point["scope"]], "status", f"{points.number(point)}..{ready or points.number(now)}", timeout=120, raw=True,
                       hint="give a folder to look in a smaller place: entropy reverse changes ID FOLDER")
    finally:
        if now:
            points.delete([now])
    out = {"changed": [], "deleted": [], "added": [], "complete": True}
    last = None
    for line in p.stdout.removesuffix("\n").split("\n"):
        if m := re.match(r"([-+ct.])[p.][u.][g.][x.][a.] (/.*)", line):
            last = out[{"-": "deleted", "+": "added"}.get(m[1], "changed")]
            last.append(m[2])
        elif last:
            last[-1] += "\n" + line                 # a name with a line break in it
    return out


def changes(opts, rest):
    if not 1 <= len(rest) <= 2:
        raise Stop("say which checkpoint", "entropy reverse changes ID [PATH]", 2)
    p = points.get(rest[0])
    path = os.path.abspath(rest[1]) if len(rest) == 2 else None
    if path and points.scope_of(path) != p["scope"]:
        raise Stop(f"{path} is not in checkpoint {p['id']}", "entropy reverse list   shows which are of your home and which of the system")
    d = differences(p, path)
    total = {k: len(d[k]) for k in ("changed", "deleted", "added")}
    if opts.get("json"):
        most = 5000
        return ui.out_json({"id": p["id"], "path": path, "counts": total, **{k: d[k][:most] for k in total}, "complete": d["complete"],
                            "truncated": any(n > most for n in total.values())})
    if not any(total.values()):
        print(f"nothing changed{' in ' + ui.clean(short(path)) if path else ''} since {ui.when(p['time'])}.")
        return
    print(f"since {ui.when(p['time'])}, {ui.clean(p['reason'])}: {summary(total)}")
    if not d["complete"]:
        ui.note("this is what 20 seconds found; there may be more.")
    # The project first, file by file; the rest by folder, because programs write all over a home.
    near = path or p["path"]
    tagged = [(mark, n) for k, mark in (("changed", c("warn", "~")), ("deleted", c("hot", "-")), ("added", c("ok", "+"))) for n in d[k]]
    inside = [(m, n) for m, n in tagged if near and (n == near or n.startswith(near.rstrip("/") + "/"))]
    show(inside, near)
    rest_of = {}
    for m, n in tagged:
        if not (near and (n == near or n.startswith(near.rstrip("/") + "/"))):
            parts = short(n).split("/")
            top = "/".join(parts[:3 if parts[0] == "~" and len(parts) > 1 and parts[1].startswith(".") else 3])
            rest_of[top] = rest_of.get(top, 0) + 1
    if rest_of:
        print(c("dim", "\nElsewhere" if inside else ""), end="\n" if inside else "")
        best = sorted(rest_of.items(), key=lambda x: (x[0].startswith("~/."), -x[1]))     # the person's folders before programs' own
        ui.table([[f"{n:,}", ui.cut(t, 90)] for t, n in best[:SHOWN]], right=(0,), indent="  ")
        if len(best) > SHOWN:
            ui.note(f"and {ui.count(len(best) - SHOWN, 'more folder')}")


def summary(total):
    words = [f"{total[k]:,} {k}" for k in ("changed", "deleted", "added") if total[k]]
    return ", ".join(words) or "nothing"


def show(tagged, near, most=40):
    """Names under NEAR, a folder that holds everything listed below it only once."""
    seen, lines = [], []
    for m, n in sorted(tagged, key=lambda x: x[1]):
        if seen and n.startswith(seen[-1][1] + "/") and seen[-1][0] == m:
            continue
        seen.append((m, n))
        lines.append(f"{ui.PAD}{m} {ui.cut(os.path.relpath(n, near) if near and n != near else short(n), 100)}")
    print("\n".join(lines[:most]))
    if len(lines) > most:
        ui.note(f"and {len(lines) - most:,} more")


# ---- marking -----------------------------------------------------------------------------------------------

def project(path):
    """The top of the git checkout PATH is in, else PATH."""
    p = path
    while p != "/":
        if os.path.exists(os.path.join(p, ".git")):
            return p if p != os.path.expanduser("~") else path
        p = os.path.dirname(p)
    return path


def mark(opts, rest):
    if opts.get("hook"):
        try:
            hook(opts)
        except Exception as e:                      # whatever the input was
            if "ENTROPY_DEBUG" in os.environ:
                raise
            import syslog                           # an agent's session must never notice
            syslog.syslog(syslog.LOG_WARNING, f"entropy: no checkpoint for this session: {e}")
        return 0
    kind = opts.get("kind", "agent" if opts.get("agent") else "manual")
    if kind not in points.KINDS:
        raise Stop(f"there is no kind '{kind}'", f"one of: {', '.join(points.KINDS)}", 2)
    if opts.get("agent"):
        p = session(opts["agent"], os.path.abspath(opts.get("path", ".")))
    else:
        path = os.path.abspath(opts["path"]) if opts.get("path") else None
        p = points.mark("system" if opts.get("system") else "home", " ".join(rest) or "marked by hand", kind, path, bool(opts.get("pin")))
        tidy_up()
    if opts.get("json"):
        return ui.out_json(p)
    if p:
        ui.done(f"checkpoint {p['id']}: {ui.clean(p['reason'])}")
    else:
        print(ui.PAD + "there is one from the last 10 minutes already")


def tidy_up():
    """Drop what is over the limits, after a new checkpoint. The checkpoint stands whatever happens here."""
    try:
        points.prune(space=False)                   # measuring is the timer's: pacman waits for this
    except (Stop, OSError) as e:
        ui.warn(f"old checkpoints were not deleted: {e}")


def session(agent, where):
    """A checkpoint for an agent that starts to work in WHERE, or None when a fresh one is there."""
    path = project(os.path.realpath(where))
    scope = points.scope_of(path)
    if not scope:
        raise Stop(f"{ui.clean(path)} is on a disk or subvolume without checkpoints", "name a folder in your home:  --path DIR")
    with (points_lock() or open(os.devnull)):
        for p in points.every((scope,)):
            if p["time"] < time.time() - 600:
                break
            if p["kind"] == "agent" and p["path"] == path:
                return None
        name = "your home" if path == os.path.expanduser("~") else os.path.basename(path) or "/"
        return points.mark(scope, f"{agent} started in {name}", "agent", path)


def points_lock():
    """Two sessions that start together take turns, for a few seconds at most."""
    from .sysu import busy_lock
    for _ in range(50):
        if f := busy_lock("mark"):
            return f
        time.sleep(0.1)


def hook(opts):
    import json
    data = json.loads("" if sys.stdin.isatty() else sys.stdin.read(1 << 20) or "{}")
    where = opts.get("path") or (isinstance(data, dict) and isinstance(data.get("cwd"), str) and data["cwd"]) or os.getcwd()
    if session(opts.get("agent", "An agent"), where):
        points.prune(space=False)


# ---- going back ----------------------------------------------------------------------------------------------

def before_agent(path, scope):
    """The checkpoint a person most likely means: before the last agent session that could have touched PATH."""
    found = [p for p in points.every((scope,)) if os.path.lexists(os.path.join(points.root_of(p), os.path.relpath(path, points.base(scope))))]
    for p in found:
        if p["kind"] == "agent" and p["path"] and (path + "/").startswith(p["path"].rstrip("/") + "/"):
            return p
    for p in found:
        if p["kind"] != "undo":
            return p
    raise Stop(f"no checkpoint has {ui.clean(short(path))}", "entropy reverse list   shows what there is")


def is_home(path, base):
    from pwd import getpwall
    above = path.rstrip("/") + "/"
    return path == base or base.startswith(above) or any(path == p.pw_dir or p.pw_dir.startswith(above) for p in getpwall() if 1000 <= p.pw_uid < 60000)


def back(opts, rest):
    path = one(rest, "which file" if opts["name"] == "file" else "which folder")
    if not path:                                    # an empty variable in a script must not mean the folder it stands in
        raise Stop(f"say which {opts['name']}: the name given is empty", "entropy reverse --help", 2)
    # The place itself may be a link; what leads to it is resolved.
    path = os.path.abspath(path)
    path = os.path.join(os.path.realpath(os.path.dirname(path)), os.path.basename(path)) if path != "/" else path
    try:
        os.stat(os.path.dirname(path))
    except FileNotFoundError:
        pass                                        # the folders above went as well: they come back
    except OSError as e:
        raise Stop(f"{ui.clean(path)}: {e.strerror}", "name it by a way that leads there")
    scope = points.scope_of(path)
    if path == "/" or not scope:
        raise Stop("the whole system goes back with  entropy reverse system" if path == "/" else
                   f"{ui.clean(path)} is on a disk or in a subvolume that has no checkpoints", "" if path == "/" else "entropy reverse list   shows what has them")
    return go(path, scope, points.get(opts["to"]) if opts.get("to") else before_agent(path, scope), opts)


def through_link(then, root):
    """True when a folder between ROOT, a snapshot, and THEN was a link: reading through it would read today's files."""
    parent = os.path.dirname(then)
    rel = os.path.relpath(parent, root)
    return rel != "." and not rel.startswith("..") and os.path.realpath(parent) != os.path.normpath(os.path.join(os.path.realpath(root), rel))


def old_name(then, path):
    """Where THEN, PATH in a checkpoint, is from before entropy-move-home gave the folder the name it has now; else nothing."""
    ours = re.compile(r"(.*/\.(?:config|cache|local/share|local/state)/)entropy(/.*)?", re.S)
    was, now = ours.fullmatch(then), ours.fullmatch(path)
    old = was and was[1] + "omarchy"
    return old + (was[2] or "") if was and now and os.path.isdir(old) and not os.path.islink(old) and os.path.islink(now[1] + "omarchy") else ""


def go(path, scope, to, opts, why="before going back"):
    import stat
    from .goback import compare, lstat
    from .sysu import as_root
    if to["scope"] != scope:
        raise Stop(f"{ui.clean(path)} is not in checkpoint {to['id']}", f"it is part of {'your home' if scope == 'home' else 'the system'}")
    b = points.base(scope)
    home = is_home(path, b)
    if home and not opts.get("whole-home"):
        raise Stop(f"that is a whole home folder: everything since {ui.when(to['time'])} would go, in every program",
                   "name a folder inside it, or add --whole-home if you mean all of it")
    dry, quiet = opts.get("dry-run"), opts.get("json")
    if scope == "system" and os.geteuid() != 0 and not dry:
        # Root from the start: only root sees all that would change, and the question has to be about all of it.
        line = ["reverse", "undo"] if opts["name"] == "undo" and opts.get("absent") else ["reverse", opts["name"] if opts["name"] != "undo" else
                "folder" if os.path.isdir(path) else "file", path, "--to", to["id"]]
        return as_root([*line, *(f"--{k}" for k in ("yes", "json", "whole-home") if opts.get(k))])
    then = os.path.join(points.root_of(to), os.path.relpath(path, b)) if path != b else points.root_of(to)
    if opts["name"] != "undo" and (old := old_name(then, path)):
        raise Stop("the folder had another name at that checkpoint", f"copy what you need from  {ui.clean(old if os.path.lexists(old) else os.path.dirname(old))}")
    if through_link(then, points.root_of(to)):
        raise Stop(f"at that checkpoint a folder above {ui.clean(short(path))} was a link, so what it held is somewhere else",
                   "name the folder that the link pointed to")
    was = lstat(then)
    if was and opts["name"] in ("folder", "file") and stat.S_ISDIR(was.st_mode) != (opts["name"] == "folder"):
        raise Stop(f"{ui.clean(path)} was a {'folder' if opts['name'] == 'file' else 'file'} then",
                   f"entropy reverse {'folder' if opts['name'] == 'file' else 'file'} {shlex.quote(path)}")
    with points.alone(scope) if not dry else contextlib.nullcontext():
        def look():
            d = compare(then, path, seen=lambda n: ui.progress(f"compared {n:,}" if n else ""), absent=bool(opts.get("absent")))
            if not os.path.isdir(points.root_of(to)):
                raise Stop(f"checkpoint {to['id']} is gone", "entropy reverse list   shows what is left")
            return d
        d = look()
        result = {"path": path, "to": to["id"], "changed": len(d.changed), "deleted": len(d.deleted), "added": len(d.added),
                  "kept": d.kept, "foreign": len(d.foreign)}
        full = lambda names: [os.path.join(path, n) if n else path for n in names]
        if not quiet:
            print(f"{ui.clean(short(path))} as it was {ui.when(to['time'])}, {ui.clean(to['reason'])} ({to['id']})")
            listed = [(m, n) for names, m in ((d.changed, c("warn", "~")), (d.deleted, c("ok", "+")), (d.added, c("hot", "-"))) for n in full(names)]
            if listed:
                show(listed, path)
                print(f"{ui.PAD}{c('pale', format(len(d.changed), ','))} go back   {c('pale', format(len(d.deleted), ','))} come back   {c('pale', format(len(d.added), ','))} get deleted")
            for n in d.kept[:5]:
                ui.note(f"{ui.clean(n)} is a subvolume or a mount of its own and stays as it is")
            if d.foreign:
                ui.note(f"{ui.count(len(d.foreign), 'name')} belong to another user and stay; with sudo they go back too")
        if dry or not len(d):
            if quiet:
                ui.out_json({**result, "done": False, "names": {"changed": full(d.changed)[:5000], "deleted": full(d.deleted)[:5000], "added": full(d.added)[:5000]}})
            elif not len(d):
                print("nothing to do: all that is yours is the same." if d.foreign else "nothing to do: it is the same.")
            return 0
        if home:
            # Twice: once for the place, once for what it means. --yes answers the first only.
            if not ui.confirm("take the whole home folder back?", opts.get("yes")):
                return 1
            if not ui.tty() and os.environ.get("ENTROPY_WHOLE_HOME") != "yes":
                raise Stop("a whole home goes back only from a terminal, where it can ask twice", "run it in a terminal window")
            if ui.tty() and not ui.confirm(f"everything you did since {ui.when(to['time'])} goes, mail and browser profiles included. Sure?"):
                return 1
        elif not ui.confirm("go back?", opts.get("yes")):
            return 1
        if not os.path.isdir(points.root_of(to)):
            raise Stop(f"checkpoint {to['id']} is gone", "entropy reverse list   shows what is left")
        return apply(path, scope, then, to, d if opts.get("yes") else None, look, result, opts, why)


def apply(path, scope, then, to, diff, look, result, opts, why):
    """Mark what there is now, then make it as it was."""
    from .goback import Back
    quiet = opts.get("json")
    undo_point = points.mark(scope, f"{why}: {short(path)}", "undo", path)
    b = points.base(scope)
    saved = os.path.join(points.root_of(undo_point), os.path.relpath(path, b)) if path != b else points.root_of(undo_point)
    diff = diff or look()                           # a question may stand for a long time, and work goes on meanwhile
    job = Back(then, path, diff, lambda n, of: ui.progress(f"{n:,} of {of:,}" if of else ""), saved)
    again = f"all that was there before is in checkpoint {undo_point['id']}: entropy reverse undo"
    try:
        with ui.stoppable():
            job.run()
    except KeyboardInterrupt:
        raise Stop(f"stopped after {job.done:,} of {len(diff):,}", f"the same command again finishes it\n{again}   takes it back", 130)
    except Stop as e:
        raise Stop(str(e), f"{e.hint}\n{again}   puts it back", e.code)
    except OSError as e:
        raise Stop(f"stopped after {job.done:,} of {len(diff):,}: {e.strerror or e}", f"the same command again finishes it\n{again}   takes it back")
    finally:
        ui.progress("")
    result.update(done=True, undo=undo_point["id"], failed=[{"path": os.path.join(path, n) if n else path, "why": w} for n, w in job.failed],
                  kept=job.kept, meanwhile=[os.path.join(path, n) if n else path for n in job.meanwhile])
    if quiet:
        ui.out_json(result)
    else:
        if job.failed:
            ui.warn(f"{ui.count(len(job.failed), 'name')} could not go back:")
            for n, w in job.failed[:SHOWN]:
                print(f"  {ui.cut(n or path, 80)}: {w}", file=sys.stderr)
            print(c("dim", "  close what uses them, or look at their permissions, then run the same command again", 2), file=sys.stderr)
        if job.meanwhile:
            ui.warn(f"{ui.count(len(job.meanwhile), 'file')} changed while this ran and stayed as they are:")
            for n in job.meanwhile[:SHOWN]:
                print(f"  {ui.cut(n or path, 90)}", file=sys.stderr)
            print(c("dim", "  close the program that writes them, then run the same command again", 2), file=sys.stderr)
        for n in job.kept[len(diff.kept):][:5]:
            ui.note(f"{ui.clean(n)} stays: it is a subvolume, a mount or another user's")
        ui.done("done")
        print(c("dim", ui.PAD + "entropy reverse undo   takes this back"))
    return 1 if job.failed or job.meanwhile else 0


def undo(opts, rest):
    from . import systemback
    if rest:
        raise Stop("entropy reverse undo takes no names", "it takes back the last time you went back", 2)
    if systemback.pending():
        if not ui.confirm("the next start uses another system. Keep the one that is running instead?", opts.get("yes")):
            return 1
        from .sysu import as_root
        return systemback.cancel() if os.geteuid() == 0 else as_root(["reverse", "undo", "--yes"])
    found = [p for p in points.every() if p["kind"] == "undo" and (p["path"] or p["scope"] == "system")]
    if not found:
        raise Stop("there is nothing to undo", "going back is what makes something to undo")
    last = found[0]
    if last["scope"] == "system" and not last["path"]:
        return system(opts, [last["id"]])
    return go(last["path"], last["scope"], last, {**opts, "name": "undo", "whole-home": True, "absent": True}, "before undoing")


# ---- the system ------------------------------------------------------------------------------------------------

def packages(root):
    """Name to version, from the names in pacman's own database."""
    try:
        names = os.listdir(os.path.join(root, "var/lib/pacman/local"))
    except OSError:
        return {}
    return {n: f"{v}-{r}" for n, v, r in (x.rsplit("-", 2) for x in names if x.count("-") >= 2)}


def system(opts, rest):
    from . import systemback
    from .sysu import as_root
    if rest:
        p = points.get(one(rest, "one checkpoint"))
        if p["scope"] != "system":
            raise Stop(f"{p['id']} is a checkpoint of your home", "entropy reverse folder PATH --to ID   goes back there")
    elif systemback.rewound() and not opts.get("to"):
        return stay(opts)
    else:
        points.need("system")
        found = points.every(("system",))
        if not found:
            raise Stop("the system has no checkpoints yet", "every update makes one")
        if not ui.tty():
            raise Stop("say which checkpoint", "\n".join(f"{x['id']}  {ui.when(x['time'])}  {x['reason']}" for x in found[:8]), 2)
        i = ui.choose(ui.align(rows(found)), "the system to start next time")
        if i is None:
            return 1
        p = found[i]
    systemback.check(p)
    now, then = packages("/"), packages(points.root_of(p))
    moved = [f"{n} {now[n]} -> {then[n]}" for n in sorted(now.keys() & then.keys()) if now[n] != then[n]]
    gone, more = sorted(now.keys() - then.keys()), sorted(then.keys() - now.keys())
    info = {"id": p["id"], "versions": moved, "removed": gone, "returned": more}
    if opts.get("dry-run") and opts.get("json"):
        return ui.out_json({**info, "done": False})
    if not opts.get("json") and not (os.geteuid() == 0 and "SUDO_UID" in os.environ and opts.get("yes")):
        print(f"the system as it was {ui.when(p['time'])}, {ui.clean(p['reason'])} ({p['id']})")
        for title, names in (("Other versions", moved), ("Not there then", gone), ("There then", more)):
            if names:
                print(f"  {title}: {len(names)}")
                for n in names[:SHOWN]:
                    ui.note(f"  {n}")
                if len(names) > SHOWN:
                    ui.note(f"  and {len(names) - SHOWN} more")
        ui.note("settings in /etc and passwords go back too. Your home stays as it is.")
    if opts.get("dry-run"):
        return 0
    if not ui.confirm("start this system next time?", opts.get("yes")):
        return 1
    if os.geteuid() != 0:
        return as_root(["reverse", "system", p["id"], "--yes", *(["--json"] if opts.get("json") else [])])
    undo_point = systemback.swap(p)
    if opts.get("json"):
        return ui.out_json({**info, "done": True, "undo": undo_point["id"], "restart": True})
    ui.done("restart to use it")
    print(c("dim", ui.PAD + "entropy reverse undo   keeps the running one after all"))


def stay(opts):
    """In a rewind: the older system that runs now, with what was changed in it since, becomes the usual one."""
    from . import systemback
    from .sysu import as_root
    if not opts.get("yes"):
        print(f"you are in a copy of checkpoint system:{systemback.rewound()}, which is gone after the next rewind.")
    if not ui.confirm("make this the system that starts from now on?", opts.get("yes")):
        return 1
    if os.geteuid() != 0:
        return as_root(["reverse", "system", "--yes"])
    systemback.swap(None)
    ui.done("restart to use it")
    print(c("dim", ui.PAD + "entropy reverse undo   keeps the newer one after all"))


# ---- the rest ----------------------------------------------------------------------------------------------------

def pin(opts, rest):
    p = points.get(one(rest, "which checkpoint"))
    points.pin(p, opts["name"] == "pin")
    print(f"{p['id']} {'stays until you unpin it' if opts['name'] == 'pin' else 'ages like the others now'}.")


def forget(opts, rest):
    p = points.get(one(rest, "which checkpoint"))
    if not ui.confirm(f"delete checkpoint {p['id']}, {ui.clean(p['reason'])}? It cannot come back.", opts.get("yes")):
        return 1
    with points.alone(p["scope"]):
        points.delete([p])
    print(f"{p['id']} is gone.")


def prune(opts, rest):
    say = (lambda p, why: None) if opts.get("json") else lambda p, why: print(f"{p['id']}  {ui.when(p['time'])}  {ui.cut(p['reason'], 60)}  {c('dim', why)}")
    gone = points.prune(bool(opts.get("dry-run")), say)
    from . import systemback
    if os.geteuid() == 0 and not opts.get("dry-run"):
        systemback.tidy()
    if opts.get("json"):
        return ui.out_json({"deleted": [p["id"] for p in gone], "used_gib": round(points.used() / (1 << 30), 2)})
    over = points.used() - (points.limits()["home_gib"] << 30)
    if over > 0 and not opts.get("dry-run"):
        ui.warn(f"pinned checkpoints and the last agent sessions still hold {ui.size(over)} more than the limit; unpin or forget one to free it.")
    if not gone:
        print("nothing to delete.")


def tidy(opts, rest):
    """For the program that prunes (src/reverse/marks.cpp), when it saw something to tidy."""
    if os.geteuid() != 0:
        raise Stop("this needs root", "sudo entropy reverse prune")
    from . import systemback
    systemback.tidy()


def setup(opts, rest):
    if os.geteuid() != 0:
        raise Stop("this needs root", "sudo systemctl restart entropy-checkpoints")
    from . import systemback
    if systemback.rewound():
        return systemback.show_snapshots(systemback.root_name())
    for scope in points.setup():
        print(f"checkpoints of {'/home' if scope == 'home' else '/'} are on.")


def timeline(opts, rest):
    found = points.every()
    if opts.get("json") or not ui.tty() or not found:
        return listing(opts, rest)
    # One snapshot of this moment serves every preview.
    now = points.mark("home", "For a comparison", "temp") if points.base("home") else None
    if now:
        os.environ["ENTROPY_NOW"] = str(points.number(now))
    try:
        i = ui.choose(ui.align(rows(found)), "pick a checkpoint", "CLICOLOR_FORCE=1 /usr/lib/entropy/entropy-py reverse changes {2} 2>&1 | head -80", [p["id"] for p in found])
    finally:
        os.environ.pop("ENTROPY_NOW", None)
        if now:
            points.delete([now])
    if i is None:
        return 0
    p = found[i]
    menu = [("what changed", lambda: changes({}, [p["id"]]))]
    if p["scope"] == "system":
        menu.append(("start this system next time", lambda: system({}, [p["id"]])))
    else:
        if p["path"] and os.path.isdir(p["path"]):
            menu.append((f"take {ui.clean(short(p["path"]))} back to here", lambda: go(p["path"], p["scope"], p, {"name": "folder", "whole-home": True})))
        menu.append(("take another file or folder back to here", lambda: elsewhere(p)))
    menu += [("unpin" if p["pinned"] else "pin", lambda: pin({"name": "unpin" if p["pinned"] else "pin"}, [p["id"]])),
             ("delete this checkpoint", lambda: forget({}, [p["id"]]))]
    j = ui.choose([m[0] for m in menu], f"{ui.clean(p['reason'])}, {ui.when(p['time'])}")
    return menu[j][1]() if j is not None else 0


def elsewhere(p):
    try:
        path = input("file or folder: ").strip()
    except EOFError:
        path = ""
    if not path:
        return 1
    path = os.path.abspath(os.path.expanduser(path))
    path = os.path.join(os.path.realpath(os.path.dirname(path)), os.path.basename(path))
    return go(path, points.scope_of(path), p, {"name": "undo"})
