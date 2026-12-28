"""Try an upgrade on a copy of the system first. The copy is a btrfs snapshot, so it costs no space and no time to make,
and `enter` runs it with its own mounts: no disks, no network, no firmware, nothing of this computer but the kernel."""
import os
import subprocess

from . import rebuild
from .sysu import have, run, tool
from .ui import note, step

COPY = "/var/lib/entropy/rehearsal"
LIB = "/usr/lib/entropy"
CACHE = "/var/cache/pacman/pkg"


def inside(root, cmd, binds=(), real=False, **kw):
    """Run CMD in the system at ROOT and return the finished process."""
    wrap = ["unshare", "--mount", "--pid", "--ipc", "--uts", *([] if real else ["--net"]), "--fork", "--kill-child", "--propagation", "private",
            f"{LIB}/enter", root, *(["--real"] if real else []), *(x for b in binds for x in ("--bind", b)), "--"]
    return subprocess.run([*wrap, *cmd], **kw)


def clear():
    if os.path.isdir(COPY):
        run("btrfs", "-q", "subvolume", "delete", "-R", COPY, check=False)


def problems(root=None, user=None, extra=()):
    """What check-system finds, as {(kind, what): why}. The checker of the running system judges both."""
    cmd = ["bash", "-s", *([user] if user else [])]
    with open(f"{LIB}/check-system") as script:
        p = inside(root, cmd, extra, stdin=script, capture_output=True, text=True) if root else subprocess.run(cmd, stdin=script, capture_output=True, text=True)
    if p.returncode:
        return {("system", "a shell"): (p.stderr.strip() or "it does not run").split("\n")[-1]}
    return {tuple(x.split("\t")[:2]): x.split("\t")[2] for x in p.stdout.splitlines() if x.count("\t") >= 2}


def images(log):
    """Build the start-up images of the copy into a folder that disappears. Returns what is wrong, or None."""
    if have("entropy-uki"):
        p = inside(COPY, [tool("entropy-uki"), "build", "--check"], stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        return None if p.returncode == 0 else "entropy-uki could not build them"
    kernels = sorted(k for k in os.listdir(f"{COPY}/usr/lib/modules") if os.path.exists(f"{COPY}/usr/lib/modules/{k}/vmlinuz"))
    for k in kernels:
        if inside(COPY, ["mkinitcpio", "-k", k, "-g", "/tmp/image"], stdin=subprocess.DEVNULL, stdout=log, stderr=log).returncode:
            return f"mkinitcpio could not build the one for {k}"
    return None if kernels else "there is no kernel"


def rehearse(pacman, user, log_path, needs=(), look=True):
    """Run PACMAN, a list of arguments, on a copy of the system. Returns the problems as a list of sentences. NEEDS: what it takes to
    build the packages that belong to one Qt, when that changes. LOOK: see whether the copy works, too."""
    clear()
    before = problems(user=user.pw_name) if look else {}
    run("btrfs", "-q", "subvolume", "snapshot", "/", COPY, hint="entropy update --no-rehearsal   skips this")
    home = [f"{user.pw_dir}:{user.pw_dir}:ro"] if os.path.isdir(user.pw_dir) else []
    try:
        if os.path.exists(f"{COPY}/var/lib/pacman/db.lck"):
            os.unlink(f"{COPY}/var/lib/pacman/db.lck")
        with open(log_path, "w") as log:
            step("upgrading a copy of the system")
            binds = [f"{CACHE}:{CACHE}:ro"] + ([b] if (b := "/var/lib/entropy/repo:/var/lib/entropy/repo:ro") and os.path.isdir("/var/lib/entropy/repo") else [])
            # The start-up images are built below, once, where a failure counts.
            hooks = "/run/hooks"
            line = f'mkdir -p {hooks}; for h in 90-entropy-uki 90-mkinitcpio-install; do ln -s /dev/null {hooks}/$h.hook; done; exec pacman --hookdir /etc/pacman.d/hooks --hookdir {hooks} "$@"'
            p = inside(COPY, ["bash", "-c", line, "bash", *pacman], binds, stdin=subprocess.DEVNULL, stdout=log, stderr=log)
            log.flush()
            if p.returncode:
                return [f"pacman stopped: {why(log_path)}"]
            if needs and (names := rebuild.stale(COPY)):
                step(f"building {' and '.join(names)} for Qt {rebuild.qt(COPY)}")
                if text := rebuild.build(inside, COPY, names, needs, binds, log, pacman[:2] if pacman[0] == "--config" else []):
                    return [f"{text}, see {log_path}"]
            if not look:
                return []
            step("checking that it still starts, shows a desktop and drives the card")
            after = problems(COPY, user.pw_name, home)
            bad = [f"{what}: {text}" for (kind, what), text in after.items() if (kind, what) not in before]
            for (kind, what), text in after.items():
                if (kind, what) in before and kind != "gone":
                    note(f"{what} has a problem already, before this update: {text}")
            step("building its start-up images")
            if text := images(log):
                bad.append(f"start-up images: {text}, see {log_path}")
            return bad
    finally:
        clear()


def why(log_path):
    """The last error pacman printed, with the lines that explain it."""
    with open(log_path, errors="replace") as f:
        lines = [x.strip() for x in f.read().split("\n") if x.strip()]
    errors = [i for i, x in enumerate(lines) if x.startswith("error:")]
    return " ".join(lines[errors[0]:][:4]).removeprefix("error: ") if errors else lines[-1] if lines else "it printed nothing"
