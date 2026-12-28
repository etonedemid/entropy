"""Running other programs, and the few things every command asks the system."""
import os
import subprocess
import sys

from .ui import Stop

ENTROPY = os.environ.get("ENTROPY_PATH", "/usr/share/entropy/desktop")


def tool(name):
    """The program to run for NAME. Tests replace one with ENTROPY_CMD_NAME=/path, dashes as underscores."""
    return os.environ.get("ENTROPY_CMD_" + name.upper().replace("-", "_"), name)


def have(name):
    from shutil import which
    return which(tool(name)) is not None


def run(name, *args, check=True, hint="", timeout=None, env=None, raw=False, **kw):
    """Run a program and return the finished process, output captured as text. A failure stops with its own last words.
    RAW: the text holds file names, so every byte of it stays what it is."""
    try:
        p = subprocess.run([tool(name), *map(str, args)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=not raw, errors=None if raw else "surrogateescape",
                           stdin=kw.pop("stdin", subprocess.DEVNULL) if "input" not in kw else None, timeout=timeout,
                           env={**os.environ, "LC_ALL": "C.UTF-8", **(env or {})}, **kw)
    except FileNotFoundError:
        if check:
            raise Stop(f"{name} is not installed", hint or f"sudo pacman -S {name}")
        return subprocess.CompletedProcess([name], 127, "", f"{name} is not installed")
    except subprocess.TimeoutExpired:
        if check:
            raise Stop(f"{name} did not finish within {timeout} s", hint)
        return subprocess.CompletedProcess([name], 124, "", f"{name} did not finish within {timeout} s")
    if raw:
        p.stdout, p.stderr = os.fsdecode(p.stdout), os.fsdecode(p.stderr)
    if check and p.returncode:
        words = (p.stderr.strip() or p.stdout.strip() or f"exit status {p.returncode}").split("\n")[-1]
        raise Stop(f"{name}: {words}", hint)
    return p


def loud(name, *args, env=None):
    """Run a program on the person's terminal and return its exit status."""
    try:
        code, stopped = patient([tool(name), *map(str, args)], env={**os.environ, **(env or {})})
    except FileNotFoundError:
        return 127
    if stopped:
        raise KeyboardInterrupt
    return code


def patient(cmd, **kw):
    """Run and wait, returning (exit status, whether Ctrl-C was pressed). The program gets the Ctrl-C itself and stops
    in its own way; it is never killed from here, which would leave locks and half an installation behind."""
    p = subprocess.Popen(cmd, **kw)
    stopped = False
    while True:
        try:
            return p.wait(), stopped
        except KeyboardInterrupt:
            stopped = True


def read(path, default=""):
    try:
        with open(path, errors="surrogateescape") as f:
            return f.read()
    except OSError:
        return default


def read_json(path, default):
    import json
    try:
        data = json.loads(read(path))
        return data if isinstance(data, type(default)) else default
    except ValueError:
        return default


def write(path, text, mode=0o644, sure=False):
    """Replace a file at once, never leaving half of it. SURE: it is on the disk when this returns, for a power cut."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = f"{path}.{os.getpid()}.tmp"
    with open(tmp, "w") as f:
        f.write(text)
        if sure:
            f.flush()
            os.fsync(f.fileno())
    os.chmod(tmp, mode)
    os.replace(tmp, path)
    if sure:
        fd = os.open(os.path.dirname(path), os.O_RDONLY)
        os.fsync(fd)
        os.close(fd)


def settings(path):
    """NAME=value lines, quotes dropped."""
    found = {}
    for line in read(path).split("\n"):
        k, eq, v = line.partition("=")
        if eq and not k.lstrip().startswith("#"):
            found[k.strip()] = v.strip().strip("'\"")
    return found


def mounted(path):
    """os.path.ismount also says yes for a btrfs subvolume, and for the empty folder that stands for one in a snapshot."""
    return any(line.split(" ")[4] == path for line in read("/proc/self/mountinfo").splitlines())


def as_root(args):
    """Run `entropy ARGS` as root on this terminal and return its exit status."""
    # Only these go along: others put a program or file in the place of a real one, here or in what root starts, and nothing in
    # a person's environment may choose what root runs. A test machine says that it is one.
    along = ("COLORTERM", "NO_COLOR", "ENTROPY_ASKED", "ENTROPY_WHOLE_HOME")
    keep = [f"{k}={v}" for k, v in os.environ.items() if k in along or (k.startswith("ENTROPY_") and os.path.exists("/etc/entropy/testing"))]
    cmd = ["/usr/bin/env", *keep, "/usr/lib/entropy/entropy-py", *args]
    if sys.stdin.isatty() or subprocess.run([tool("sudo"), "-n", "true"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
        cmd = [tool("sudo"), *cmd]
    elif os.environ.get("WAYLAND_DISPLAY") and have("pkexec"):
        cmd = [tool("pkexec"), *cmd]
    else:
        raise Stop("this needs the administrator password and there is no terminal to ask in", f"sudo entropy {' '.join(args)}")
    sys.stdout.flush()
    return patient(cmd)[0]


def person():
    """The desktop user, also when running under sudo or pkexec: a passwd entry."""
    import pwd
    uid = int(os.environ.get("SUDO_UID") or os.environ.get("PKEXEC_UID") or os.getuid())
    if uid == 0:
        homes = [p for p in pwd.getpwall() if 1000 <= p.pw_uid < 60000]
        if homes:
            return homes[0]
    return pwd.getpwuid(uid)


def busy_lock(name):
    """Hold a lock for as long as the returned file stays open, or None when someone else has it."""
    import fcntl
    base = "/run" if os.geteuid() == 0 else os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    if not os.path.isdir(base):
        base = os.path.expanduser("~/.cache")       # no login session, such as a plain ssh command or a timer
        os.makedirs(base, exist_ok=True)
    try:
        f = open(os.path.join(base, f"entropy-{name}.lock"), "a")
        fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        return f
    except OSError:
        return None
