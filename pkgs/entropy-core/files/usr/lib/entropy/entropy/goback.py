"""Compare a folder with the same folder in a snapshot, and make it as it was. No other program is involved.

An unchanged file keeps its inode number and its change time in a snapshot, and no program can set the change time, so
comparing those two finds every change to content, owner, mode and attributes without reading anything."""
import errno
import fcntl
import os
import re
import stat
import struct
import time

from .ui import Stop

FICLONE, GETFLAGS, SETFLAGS, NOCOW = 0x40049409, 0x80086601, 0x40086602, 0x00800000


class Diff:
    """Names are relative to the folder; "" is the folder itself."""
    def __init__(self):
        self.changed, self.deleted, self.added = [], [], []     # deleted: gone since the checkpoint, so it comes back
        self.kept = []          # nested subvolumes and mounts: not in any checkpoint, never touched
        self.foreign = []       # belongs to someone else, or cannot be read
        self.links = {}         # files of several names, by their number then, that are as they were: (one name, what it is now)
        self.complete = True

    def __len__(self):
        return len(self.changed) + len(self.deleted) + len(self.added)


def lstat(path):
    try:
        return os.lstat(path)
    except (FileNotFoundError, NotADirectoryError):
        return None
    except OSError as e:
        if e.errno != errno.ELOOP:                  # a link on the way that leads back to itself: there is nothing there
            raise
        return None


def mounts():
    """Every place something is mounted on. A bind mount of the same disk looks like any other folder."""
    try:
        with open("/proc/self/mountinfo", errors="surrogateescape") as f:
            return {re.sub(r"\\([0-7]{3})", lambda m: chr(int(m[1], 8)), line.split(" ")[4]) for line in f}
    except OSError:
        return set()


def xattrs(path):
    try:
        return {n: os.getxattr(path, n, follow_symlinks=False) for n in os.listxattr(path, follow_symlinks=False)}
    except OSError:
        return {}


def same_bytes(a, b):
    with open(a, "rb", 0) as x, open(b, "rb", 0) as y:
        while True:
            p, q = x.read(1 << 20), y.read(1 << 20)
            if p != q:
                return False
            if not p:
                return True


def same(x, y, a, b):
    """X and Y are the lstat results of A and B, both of the same type and not folders."""
    if x.st_ino == y.st_ino and x.st_ctime_ns == y.st_ctime_ns:
        return True
    if (x.st_size, x.st_mode, x.st_uid, x.st_gid) != (y.st_size, y.st_mode, y.st_uid, y.st_gid):
        return False
    if stat.S_ISLNK(x.st_mode):
        return os.readlink(a) == os.readlink(b)
    if x.st_mtime_ns != y.st_mtime_ns:
        return False
    if stat.S_ISREG(x.st_mode):                     # brought back earlier: same everything, new inode
        return xattrs(a) == xattrs(b) and same_bytes(a, b)
    return x.st_rdev == y.st_rdev


def compare(then, now, seconds=None, seen=lambda n: None, absent=False):
    """What happened between THEN (a folder or file in a snapshot) and NOW (the same place today). With ABSENT, a THEN
    that does not exist means that NOW did not either, so all of it was added: how bringing something back is undone."""
    d, end = Diff(), time.monotonic() + seconds if seconds else None
    top_then, top_now = lstat(then), lstat(now)
    place = now
    while lstat(place) is None:
        place = os.path.dirname(place)
    dev_now = os.lstat(place).st_dev
    if top_then is None and not (absent and top_now is not None):
        raise Stop("it did not exist at that checkpoint", "pick an older one, or a newer one: entropy reverse list")
    me, mounted = os.geteuid(), mounts()
    todo, n = [("", top_then, top_now)], 0
    while todo:
        rel, x, y = todo.pop()
        n += 1
        if n % 5000 == 0:
            seen(n)
            if end and time.monotonic() > end:
                d.complete = False
                break
        a, b = (os.path.join(then, rel), os.path.join(now, rel)) if rel else (then, now)
        if (not x or stat.S_ISSOCK(x.st_mode)) and (not y or stat.S_ISSOCK(y.st_mode)) and (x or y):
            continue                                # a socket holds nothing; one that took a file's or folder's place gives way
        if y and ((stat.S_ISDIR(y.st_mode) and (y.st_dev != dev_now or (y.st_ino == 256 and rel))) or (rel and b in mounted)):
            d.kept.append(rel)
            continue
        if me and y and y.st_uid != me:
            # What another user made or changed stays: it could be deleted or replaced here, and never brought back.
            untouched = x and x.st_ino == y.st_ino and x.st_ctime_ns == y.st_ctime_ns
            if not untouched and not (x and stat.S_ISDIR(x.st_mode) and stat.S_ISDIR(y.st_mode)):
                d.foreign.append(rel)
                continue
        if x is None:
            d.added.append(rel)
            continue
        if x.st_ino == 2 and stat.S_ISDIR(x.st_mode):
            continue                                # the empty stand-in for a subvolume that was here
        if me and x.st_uid != me:
            if y is None or stat.S_IFMT(x.st_mode) != stat.S_IFMT(y.st_mode) or not (stat.S_ISDIR(x.st_mode) or (x.st_ino == y.st_ino and x.st_ctime_ns == y.st_ctime_ns)):
                d.foreign.append(rel)
                continue
        try:
            if y is None:
                d.deleted.append(rel)
            elif stat.S_IFMT(x.st_mode) != stat.S_IFMT(y.st_mode):
                d.changed.append(rel)
                y = None if stat.S_ISDIR(x.st_mode) else y
            elif not stat.S_ISDIR(x.st_mode):
                if not same(x, y, a, b):
                    d.changed.append(rel)
                elif x.st_nlink > 1 and stat.S_ISREG(x.st_mode):
                    d.links.setdefault(x.st_ino, (b, y))
            elif (x.st_mode, x.st_uid, x.st_gid) != (y.st_mode, y.st_uid, y.st_gid):
                d.changed.append(rel)
            if stat.S_ISDIR(x.st_mode):
                with os.scandir(a) as i:
                    old = {e.name: e for e in i}
                new = {}
                if y is not None:
                    try:
                        with os.scandir(b) as i:
                            new = {e.name: e for e in i}
                    except (FileNotFoundError, NotADirectoryError):
                        d.deleted.append(rel)       # it went while we were looking, so all of it comes back
                join = rel + "/" if rel else ""
                # Reversed, so that popping visits names in order and a folder comes before what is in it.
                for name in sorted(old.keys() | new.keys(), reverse=True):
                    p, q = old.get(name), new.get(name)
                    try:
                        todo.append((join + name, p and p.stat(follow_symlinks=False), q and q.stat(follow_symlinks=False)))
                    except FileNotFoundError:
                        todo.append((join + name, p and lstat(p.path), q and lstat(q.path)))
        except PermissionError:
            d.foreign.append(rel)
        except FileNotFoundError:
            pass                                    # whether that was the checkpoint is looked at below
    # A checkpoint goes all at once. Had it gone meanwhile, what was not read from it would look added since.
    if top_then is not None and lstat(then) is None:
        raise Stop("the checkpoint disappeared while it was being read", "entropy reverse list   shows what is left")
    seen(0)
    return d


# ---- making it so ----------------------------------------------------------------------------------------------

class Back:
    """Brings NOW back to THEN by a Diff. Files are made beside their place and moved into it, so a name never holds
    half a file; what was added goes last, so a full disk stops this before anything is deleted.

    SAVED is the same place in the checkpoint made just before. A file is replaced or deleted only while it is still
    exactly what that checkpoint holds, so whatever a program writes meanwhile stays and nothing is ever lost."""
    def __init__(self, then, now, diff, seen=lambda n, of: None, saved=None):
        self.then, self.now, self.diff, self.seen, self.saved = then, now, diff, seen, saved
        self.done = self.removed = self.serial = 0
        self.failed, self.kept, self.meanwhile = [], list(diff.kept), []
        self.links, self.folders, self.opened, self.touched = dict(diff.links), set(), {}, set()
        self.me, self.mounted = os.geteuid(), mounts()

    def a(self, rel):
        return os.path.join(self.then, rel) if rel else self.then

    def b(self, rel):
        return os.path.join(self.now, rel) if rel else self.now

    def run(self):
        total = len(self.diff)
        was_there = lstat(self.then) is not None
        if was_there:
            self.parents(self.then, self.now)
        self.above = lstat(os.path.dirname(self.now))
        try:
            for rel in sorted(self.diff.changed + self.diff.deleted):
                self.each(rel, self.bring)
                self.seen(self.done, total)
            for rel in self.diff.added:
                self.each(rel, self.drop)
                self.seen(self.done, total)
            # Children first: making a file in a folder changes the folder's own time, and in one that is closed again nothing can be reached.
            own = {self.b(rel): rel for rel in self.folders}
            for path in sorted(sorted(own.keys() | self.opened.keys()), key=lambda p: p.count("/"), reverse=True):
                if (rel := own.get(path)) is None:
                    self.close_again(path)
                    continue
                try:
                    x, y = lstat(self.a(rel)), lstat(path)
                    if x is None and was_there and lstat(self.then) is None:
                        raise Stop(f"the checkpoint disappeared after {self.done:,} of {len(self.diff):,}", "entropy reverse list   shows what is left")
                    if x and y and stat.S_ISDIR(x.st_mode) and stat.S_ISDIR(y.st_mode) and not self.blocked(rel):
                        self.dress(path, x, self.a(rel))
                        self.opened.pop(path, None)
                except OSError as e:
                    self.failed.append((rel, e.strerror))
                self.close_again(path)
        finally:
            for path in sorted(self.opened, reverse=True):      # from the inside out
                self.close_again(path)
        self.seen(0, 0)
        return self

    def parents(self, then, now):
        """The folders above, when they went too, come back as they were, without the rest of what was in them."""
        then, now = os.path.dirname(then), os.path.dirname(now)
        if lstat(now) is None:
            self.parents(then, now)
            os.mkdir(now)
            self.dress(now, os.lstat(then), then)

    def blocked(self, rel):
        """True when a link or a file stands where a folder above REL belongs. Writing on would end up elsewhere."""
        s = lstat(os.path.dirname(self.now))
        if self.above and s and (s.st_ino != self.above.st_ino or s.st_dev != self.above.st_dev):
            return True                             # what is there now is another folder, or a link to one
        above = os.path.dirname(self.b(rel)) if rel else ""
        while len(above) > len(self.now):
            try:
                s = lstat(above)
            except PermissionError:
                s = None                            # in a folder nobody may enter: the step itself says so
            if s and not stat.S_ISDIR(s.st_mode):
                return True
            above = os.path.dirname(above)
        return False

    def each(self, rel, do):
        if self.blocked(rel):
            self.failed.append((rel, "something that stayed is in the way"))
            return
        try:
            try:
                did = do(rel)
            except PermissionError:
                if not self.open_up(os.path.dirname(self.b(rel))):
                    raise
                did = do(rel)
            if did is not False:
                self.done += 1
            self.folders.add(os.path.dirname(rel) if rel else rel)
        except OSError as e:
            if e.errno in (errno.ENOSPC, errno.EDQUOT):
                gone = f"{self.removed:,} were deleted already" if self.removed else "Nothing was deleted"
                raise Stop(f"the disk is full, so this stopped after {self.done:,} of {len(self.diff):,}. {gone}",
                           "free some space, then run the same command again")
            if lstat(self.then) is None and self.diff.changed + self.diff.deleted:
                raise Stop(f"the checkpoint disappeared after {self.done:,} of {len(self.diff):,}", "entropy reverse list   shows what is left")
            self.failed.append((rel, e.strerror or str(e)))

    def open_up(self, folder):
        """A folder of ours that is closed to us, such as the read-only ones of Go's module cache, opens for a moment."""
        try:
            s = os.lstat(folder)
            if s.st_uid != self.me or s.st_mode & 0o700 == 0o700:
                return False
            os.chmod(folder, stat.S_IMODE(s.st_mode) | 0o700)
            self.opened.setdefault(folder, (stat.S_IMODE(s.st_mode), s.st_ino))
            return True
        except OSError:
            return False

    def close_again(self, path):
        """Only the folder that was opened: a link may have its name by now, and chmod goes through links."""
        if path not in self.opened:
            return
        mode, inode = self.opened.pop(path)
        try:
            s = os.lstat(path)
            if s.st_ino == inode and stat.S_ISDIR(s.st_mode):
                os.chmod(path, mode)
        except OSError:
            pass

    def spare(self, path, s=None):
        """True when PATH has to stay, because the checkpoint made just before could not bring it back."""
        s = s or lstat(path)
        if s is None or stat.S_ISDIR(s.st_mode) or self.saved is None:
            return False
        rel = path[len(self.now):].lstrip("/")
        k = lstat(os.path.join(self.saved, rel) if rel else self.saved)
        # Taking one name of a hard link away changes the change time of the others, by our own doing.
        if k and (k.st_ino, k.st_size, k.st_mtime_ns) == (s.st_ino, s.st_size, s.st_mtime_ns) and (k.st_ctime_ns == s.st_ctime_ns or s.st_ino in self.touched):
            if s.st_nlink > 1:
                self.touched.add(s.st_ino)
            return False
        self.meanwhile.append(rel)
        return True

    def bring(self, rel):
        a, b = self.a(rel), self.b(rel)
        x, y = os.lstat(a), lstat(b)
        # A folder in place of a file, or the other way: what comes back is ready before the other goes.
        other = y and stat.S_ISDIR(x.st_mode) != stat.S_ISDIR(y.st_mode)
        if stat.S_ISDIR(x.st_mode):
            if y is None:
                os.mkdir(b, 0o700)
            elif other:
                tmp = self.beside(b)
                os.mkdir(tmp, 0o700)
                try:
                    self.drop(rel, count=False)
                    if lstat(b):
                        return False
                    os.rename(tmp, b)
                finally:
                    if lstat(tmp):
                        os.rmdir(tmp)
            self.folders.add(rel)
            return
        tmp = self.beside(b)
        linked = self.one_more_name(x, tmp)
        try:
            if not linked:
                if stat.S_ISREG(x.st_mode):
                    self.clone(a, tmp, x)
                elif stat.S_ISLNK(x.st_mode):
                    os.symlink(os.readlink(a), tmp)
                else:
                    os.mknod(tmp, x.st_mode, x.st_rdev)
                self.dress(tmp, x, a)
            new = os.lstat(tmp)
            if other:
                self.drop(rel)
                if lstat(b):                        # something in there has to stay, so it stays
                    os.unlink(tmp)
                    return False
            # Looked at last, right before the name changes hands.
            if self.spare(b):
                os.unlink(tmp)
                return False
            os.rename(tmp, b)
            if linked and lstat(tmp):
                os.unlink(tmp)                      # both names were the same file already, so nothing moved
        except BaseException:
            try:
                os.unlink(tmp)
            except OSError:
                pass
            raise
        if x.st_nlink > 1 and not linked:
            self.links[x.st_ino] = (b, new)

    def one_more_name(self, x, tmp):
        """TMP becomes one more name of the file that has X's names now, unless somebody wrote to it or put another there meanwhile."""
        if x.st_nlink < 2 or x.st_ino not in self.links:
            return False
        path, was = self.links[x.st_ino]
        try:
            os.link(path, tmp, follow_symlinks=False)
        except OSError as e:
            if e.errno in (errno.ENOSPC, errno.EDQUOT, errno.EIO, errno.EROFS):
                raise
            return False
        s = os.lstat(tmp)
        if (s.st_ino, s.st_size, s.st_mtime_ns) != (was.st_ino, was.st_size, was.st_mtime_ns):
            os.unlink(tmp)
            return False
        self.touched.add(s.st_ino)
        return True

    def beside(self, path):
        self.serial += 1
        return os.path.join(os.path.dirname(path), f".entropy-{os.getpid()}-{self.serial}")

    def clone(self, a, tmp, x):
        src = os.open(a, os.O_RDONLY | os.O_NOFOLLOW)
        try:
            dst = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            try:
                try:
                    flags = struct.unpack("i", fcntl.ioctl(src, GETFLAGS, b"\0" * 4))[0]
                    if flags & NOCOW:               # such a file shares its data only with another of its kind
                        fcntl.ioctl(dst, SETFLAGS, struct.pack("i", flags & NOCOW))
                except OSError:
                    pass
                try:
                    fcntl.ioctl(dst, FICLONE, src)
                except OSError as e:
                    if e.errno not in (errno.EOPNOTSUPP, errno.EXDEV, errno.EINVAL, errno.ENOTTY):
                        raise
                    left = x.st_size
                    while left > 0 and (n := os.sendfile(dst, src, None, min(left, 1 << 30))):
                        left -= n
            finally:
                os.close(dst)
        finally:
            os.close(src)

    def dress(self, path, x, model):
        """Owner, attributes, mode and times of MODEL, in the order that keeps each."""
        if os.geteuid() == 0:
            os.chown(path, x.st_uid, x.st_gid, follow_symlinks=False)
        elif x.st_gid != os.lstat(path).st_gid:
            try:
                os.chown(path, -1, x.st_gid, follow_symlinks=False)
            except PermissionError:
                pass                                # a group we are not in
        if not stat.S_ISLNK(x.st_mode):
            want, have = xattrs(model), xattrs(path)
            # Only who may write there sets an attribute, and an access list may take that away: it comes last.
            if self.me and want != have and not (mode := os.lstat(path).st_mode) & 0o200:
                self.quiet(os.chmod, path, stat.S_IMODE(mode) | 0o200)
            for name in have.keys() - want.keys():
                self.quiet(os.removexattr, path, name)
            for name, value in sorted(want.items(), key=lambda x: x[0].startswith("system.")):
                if have.get(name) != value:
                    self.quiet(os.setxattr, path, name, value)
            os.chmod(path, stat.S_IMODE(x.st_mode))
        os.utime(path, ns=(x.st_atime_ns, x.st_mtime_ns), follow_symlinks=False)

    @staticmethod
    def quiet(do, *args):
        try:
            do(*args)
        except OSError as e:
            if e.errno in (errno.ENOSPC, errno.EDQUOT):
                raise

    def drop(self, rel, count=True):
        """Delete what was added since, never crossing into another subvolume or mount, and never what is not ours."""
        top = self.b(rel)
        s = lstat(top)
        if s is None:
            return
        dev = s.st_dev
        stays = lambda path, st: st.st_dev != dev or st.st_ino == 256 or path in self.mounted or (self.me and st.st_uid != self.me)
        if not stat.S_ISDIR(s.st_mode):
            if top in self.mounted or (self.me and s.st_uid != self.me):
                self.kept.append(rel)
                return False
            if self.spare(top, s):
                return False
            os.unlink(top)
            self.removed += count
            return
        if top in self.mounted or (self.me and s.st_uid != self.me):
            self.kept.append(rel)
            return False
        stack, clear = [top], []
        while stack:
            f = stack.pop()
            clear.append(f)
            try:
                entries = list(os.scandir(f))
            except PermissionError:
                if not self.open_up(f):
                    raise
                entries = list(os.scandir(f))
            for e in entries:
                try:
                    st = e.stat(follow_symlinks=False)
                except FileNotFoundError:
                    continue
                if stays(e.path, st):
                    self.kept.append(os.path.relpath(e.path, self.now))
                elif stat.S_ISDIR(st.st_mode):
                    stack.append(e.path)
                elif not self.spare(e.path, st):
                    try:
                        os.unlink(e.path)
                    except PermissionError:
                        if not self.open_up(f):
                            raise
                        os.unlink(e.path)
                    self.removed += count
        for f in reversed(clear):
            try:
                try:
                    os.rmdir(f)
                except PermissionError:
                    if not self.open_up(os.path.dirname(f)):
                        raise
                    os.rmdir(f)
            except OSError as e:
                if e.errno not in (errno.ENOTEMPTY, errno.ENOENT):
                    raise
