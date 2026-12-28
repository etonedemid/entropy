"""What an update tells its window (docs/updater.md): which step it is at, how far, and how it ended. One file, written anew
when something changed. Nothing that goes wrong with telling may hold up the update itself."""
import contextlib
import json
import os
import re
import signal
import threading
import time

from .sysu import read, read_json, write

RUN = os.environ.get("ENTROPY_RUN") or "/run/entropy"
ROOT, STOP = f"{RUN}/update.json", f"{RUN}/update.stop"
ROOTS, PERSONS = ("look", "mark", "keys", "download", "install", "images"), ("finish", "aur")
WINDOW = os.environ.get("ENTROPY_WINDOW") == "1"        # started by the updater, with no terminal
CACHE = "/var/cache/pacman/pkg"
PACMAN_LOG = "/var/log/pacman.log"


def born(pid):
    """When a process began, in ticks since the computer did: with its number it names that process and no later one."""
    fields = read(f"/proc/{pid}/stat").rpartition(")")[2].split()
    return int(fields[19]) if len(fields) > 19 and fields[0] not in "ZX" else 0


def alive(data):
    return bool(data.get("pid") and data.get("born")) and born(data["pid"]) == data["born"]


def persons(name=""):
    """The updater's folder in the person's session, or "" where there is none."""
    base = os.environ.get("XDG_RUNTIME_DIR") or ""
    return f"{base}/entropy/updater/{name}" if os.path.isdir(base) else ""


class Report:
    def __init__(self, path, steps, stop="", person=None, last="", **more):
        self.path, self.last, self.stop, self.fifo, self.meter, self.said, self.wanted = path, last, stop, None, None, "", False
        self.lock, self.over = threading.RLock(), threading.Event()
        pid = os.getpid()
        self.data = {"version": 1, "run": f"{read('/proc/sys/kernel/random/boot_id')[:8]}-{born(pid)}-{pid}", "pid": pid, "born": born(pid),
                     "by": "window" if WINDOW else "terminal", "person": person if person is not None else os.getuid(), "state": "running",
                     "started": int(time.time()), "ended": 0, "steps": [{"id": s, "state": "waiting", "at": 0, "of": 0, "unit": "", "now": ""} for s in steps],
                     "stoppable": False, "error": None, **more}
        with contextlib.suppress(OSError):
            if path:
                os.makedirs(os.path.dirname(path), mode=0o755, exist_ok=True)
            if stop:
                self.listen()
        if signal.getsignal(signal.SIGINT) == signal.SIG_IGN:       # who started us in the background of a script left it so
            signal.signal(signal.SIGINT, signal.default_int_handler)
        self.put()
        threading.Thread(target=self.beat, daemon=True).start()

    def listen(self):
        """The person may ask root's part to stop: one byte into a pipe that is theirs. Root looks at no file of theirs for it."""
        with contextlib.suppress(FileNotFoundError):
            os.unlink(self.stop)
        os.mkfifo(self.stop, 0o600)
        self.fifo = os.open(self.stop, os.O_RDWR | os.O_NONBLOCK | os.O_NOFOLLOW)
        os.fchown(self.fifo, self.data["person"], -1)
        self.data["stoppable"] = True

    def beat(self):
        while not self.over.wait(0.3):
            with contextlib.suppress(Exception), self.lock:
                self.look()
                self.put()                              # one that found no room is tried again
                if self.data["stoppable"] and self.asked():
                    self.data["stoppable"], self.wanted = False, True
                    self.put()
                    os.killpg(0, signal.SIGINT)         # as Ctrl-C does it: to us and to what runs for us

    def asked(self):
        if self.fifo is None:
            return False
        try:
            return bool(os.read(self.fifo, 4096))
        except OSError:
            return False

    def look(self):
        busy = self.busy()
        if busy and self.meter:
            busy["at"], busy["now"] = self.meter()
            self.put()

    def put(self):
        """Write it, when it says something new."""
        with self.lock:
            text = json.dumps(self.data)
            if text == self.said or not self.path:
                return
            with contextlib.suppress(OSError):
                tmp = f"{self.path}.{os.getpid()}.tmp"
                fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | os.O_NOFOLLOW, 0o644)
                with os.fdopen(fd, "w") as f:
                    f.write(text)
                    if os.geteuid() == 0:
                        os.fchmod(fd, 0o644)
                os.replace(tmp, self.path)
                self.said = text

    def busy(self):
        return next((s for s in self.data["steps"] if s["state"] == "busy"), None)

    def tell(self, **more):
        with self.lock:
            self.data.update(more)
            self.put()

    def step(self, name, of=0, unit="", now="", meter=None):
        """The next step begins, and with that the one before it went well."""
        with self.lock:
            self.close("ok")
            self.meter = meter
            for s in self.data["steps"]:
                if s["id"] == name:
                    s.update(state="busy", at=0, of=of, unit=unit if of else "", now=now)
            self.put()

    def now(self, what):
        """What the step in work is at, when that is no package."""
        with self.lock:
            self.meter = None
            if s := self.busy():
                s.update(now=what, at=s["of"])
            self.put()

    def close(self, state):
        with self.lock:
            if s := self.busy():
                if self.meter and state != "ok":
                    with contextlib.suppress(Exception):
                        s["at"], s["now"] = self.meter()
                s["state"] = state
                if state == "ok":
                    s.update(at=s["of"], now="")
            self.meter = None

    def skip(self, *names):
        with self.lock:
            self.close("ok")
            for s in self.data["steps"]:
                if s["id"] in names:
                    s["state"] = "skipped"
            self.put()

    def failed(self, name):
        """The step in work, or one that was tried again before, has something that did not finish."""
        with self.lock:
            self.close("failed")
            for s in self.data["steps"]:
                if s["id"] == name:
                    s["state"] = "failed"
            self.put()

    def no_stop(self):
        """From here on nothing stops it. Who asked before gets their stop now."""
        with self.lock:
            was, self.data["stoppable"] = self.data["stoppable"], False
            if was and self.asked():
                raise KeyboardInterrupt
            self.put()
        if self.wanted:
            time.sleep(2)                               # the Ctrl-C is on its way to us
            raise KeyboardInterrupt

    def may_stop(self):
        self.tell(stoppable=self.fifo is not None)

    def end(self, state, text="", hint="", **more):
        with self.lock:
            if self.over.is_set():
                return
            step = (self.busy() or next((s for s in self.data["steps"][::-1] if s["state"] != "waiting"), {})).get("id", "")
            self.close({"done": "ok", "stopped": "skipped"}.get(state, "failed"))
            self.data.update(state=state, ended=int(time.time()), stoppable=False, error={"text": text, "hint": hint, "step": step} if text else None, **more)
            self.put()
            for _ in range(20):                         # a disk that is full this moment would leave "running" behind
                if not self.path or self.said == json.dumps(self.data):
                    break
                time.sleep(0.2)
                self.put()
            if self.last and state == "done":
                with contextlib.suppress(OSError):
                    write(self.last, self.said, sure=True)
            self.over.set()
            if self.fifo is not None:
                os.close(self.fifo)
                with contextlib.suppress(OSError):
                    os.unlink(self.stop)
                self.fifo = None

    def __enter__(self):
        return self

    def __exit__(self, kind, e, trace):
        if e is None:
            self.end("done")
        elif isinstance(e, KeyboardInterrupt):
            self.end("stopped", "stopped")
        elif isinstance(e, Exception):
            self.end("stopped" if getattr(e, "code", 1) == 130 else "failed", *plain(e))
        else:
            self.end("failed", "it ended in the middle")
        return False


def plain(e):
    """An error in two lines for the window. SEEN is what to say there, where no terminal has the lines above."""
    text, hint = getattr(e, "seen", None) or (None, None)
    hint = hint or str(getattr(e, "hint", "")).split("\n")[0]
    return text or str(e) or type(e).__name__, re.sub(r" {2,}", " ", hint)


def refuse(e):
    """Root's part could not begin, because something else holds the lock. Said only when that is no update that tells for itself."""
    time.sleep(0.5)
    if not alive(read_json(ROOT, {})):
        Report(ROOT, ROOTS).end("failed", *plain(e))


# ---- how far it is ------------------------------------------------------------------------------------------------

class Download:
    """Bytes that arrived in pacman's cache, of the files in WANT. pacman fills NAME.part in a folder of its own there."""
    def __init__(self, want):
        self.want = want                                # file name -> package
        self.first = self.sizes()

    def sizes(self):
        found, self.now = {}, ""
        folders = [CACHE]
        for folder in folders:
            with contextlib.suppress(OSError), os.scandir(folder) as listed:
                for e in listed:
                    name = e.name.removesuffix(".part")
                    if name in self.want:
                        with contextlib.suppress(OSError):
                            found[name] = max(found.get(name, 0), e.stat(follow_symlinks=False).st_size)
                            if e.name.endswith(".part") or folder != CACHE:
                                self.now = self.want[name]
                    elif folder == CACHE and e.name.startswith("download-") and e.is_dir(follow_symlinks=False):
                        folders.append(e.path)
        return found

    def __call__(self):
        return sum(max(0, size - self.first.get(name, 0)) for name, size in self.sizes().items()), self.now


def size(path):
    try:
        return os.stat(path).st_size
    except OSError:
        return 0


def since(path, start, most=4 << 20, last=0):
    """What was written into the file from START on: the first bytes, or the LAST ones."""
    try:
        with open(path, "rb") as f:
            end = os.fstat(f.fileno()).st_size
            f.seek(max(start if start <= end else 0, end - last if last else 0))
            return f.read(last or most).decode(errors="replace")
    except OSError:
        return ""


class Packages:
    """Packages that pacman has put in, by its own log; the one in work by what it PRINTED."""
    def __init__(self, names, printed):
        self.names, self.printed, self.log_at, self.printed_at = set(names), printed, size(PACMAN_LOG), size(printed)

    def __call__(self):
        done = [m for m in re.findall(r"\[ALPM\] (?:installed|upgraded|reinstalled|downgraded) (\S+) \(", since(PACMAN_LOG, self.log_at)) if m in self.names]
        busy = re.findall(r"^(?:\(\s*\d+/\d+\) )?(?:installing|upgrading|reinstalling|downgrading) (\S+?)\.\.\.", since(self.printed, self.printed_at), re.M)
        return len(set(done)), (busy or done or [""])[-1]
