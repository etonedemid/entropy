#!/usr/bin/python3
# Author: etonedemid
"""What the desktop icons do with files.  files.py COMMAND ...

  list                          the desktop folder and what is in it, as JSON
  open PATH...                  a launcher starts its program, anything else opens in its own
  apps PATH                     the programs that open such a file, as JSON
  with APP PATH...              open in this one
  rename PATH NAME              prints the new file name, as these all do, in a JSON list
  folder NAME                   a new folder
  take move|copy|link DIR       brings what stdin says, a JSON list of addresses (file://...)
  copy PATH...                  on the clipboard, as files
  paste DIR                     from there; what was cut in a file manager moves
  trash PATH...                 to the trash, from where it can come back
  allow PATH                    let a launcher start its program

Nothing here overwrites a file: a taken name gets a number. A copy has its name only once it is whole, and what moves to
another disk is deleted there only after that. Mistakes are told as a notice and end with 1; the rest is done all the same.
A PATH that starts with file:// is one whose name is not UTF-8."""
import errno, json, os, re, shutil, signal, stat, subprocess, sys, tempfile, time
from urllib.parse import quote

import gi
gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib

ENTRY = "Desktop Entry"
PICTURES = {"image/png", "image/jpeg", "image/webp", "image/gif", "image/bmp", "image/svg+xml", "image/avif"}


class Trouble(Exception):
    pass


MISTAKES = (Trouble, GLib.Error, OSError, UnicodeError, subprocess.SubprocessError)          # shutil.Error is an OSError


def words(e):
    if isinstance(e, shutil.Error) and e.args and isinstance(e.args[0], list):
        e = e.args[0][0][-1]
    return str(getattr(e, "message", None) or getattr(e, "strerror", None) or e)[:300]


def shown(name):
    """The name as text; old archives bring names that are not UTF-8."""
    return os.fsencode(name).decode("utf-8", "replace")


def key(name):
    """What the desktop calls a file. Two names that are not UTF-8 may look the same, and must not be the same."""
    return name if shown(name) == name else "\ufffd" + quote(os.fsencode(name))


def tell(bad):
    """bad: pairs of a file name and what went wrong with it."""
    lines = [f"{shown(name)}: {said}" if name else said for name, said in bad]
    print("\n".join(lines), file=sys.stderr)
    about, said = (shown(bad[0][0]) or "Desktop", bad[0][1]) if len(bad) == 1 else (f"{len(bad)} files", "\n".join(lines[:4] + ["..."] * (len(lines) > 4)))
    try:
        subprocess.run(["notify-send", "-a", "Desktop", "--", about[:200], said], check=False)
    except OSError:
        pass


def each(paths, do):
    """One after the other; a mistake with one does not stop the rest."""
    done, bad = [], []
    for path in paths:
        try:
            done.append(do(path))
        except MISTAKES as e:
            bad.append((os.path.basename(path), words(e)))
    return [d for d in done if d], bad


def folder():
    """The desktop folder, or nothing where the person switched it off (it is the home folder itself then)."""
    path = GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_DESKTOP) or os.path.expanduser("~/Desktop")
    return "" if os.path.realpath(path) == os.path.realpath(os.path.expanduser("~")) else path


def launcher(path):
    """A desktop entry's own words, or None if this is not one."""
    if not path.endswith(".desktop") or not os.path.isfile(path):
        return None
    keys = GLib.KeyFile()
    try:
        with open(path, "rb") as f:                                         # KDE writes URL[$e]=, which GLib does not take
            said = re.sub(rb"(?m)^([A-Za-z0-9-]+(?:\[[^]$]+\])?)\[\$[a-z]+\]", rb"\1", f.read(1 << 20))
        keys.load_from_bytes(GLib.Bytes.new(said), GLib.KeyFileFlags.KEEP_COMMENTS | GLib.KeyFileFlags.KEEP_TRANSLATIONS)
        return keys if text(keys, "Type") in ("Application", "Link") else None
    except (GLib.Error, OSError):
        return None


def text(keys, key, local=False):
    try:
        return keys.get_locale_string(ENTRY, key, None) if local else keys.get_string(ENTRY, key)
    except GLib.Error:
        return ""


def address(keys):
    url = text(keys, "URL").replace("$HOME", os.path.expanduser("~"))
    return Gio.File.new_for_path(url).get_uri() if url.startswith("/") else url


def trusted(path):
    """A launcher runs a command, and a download can be one. It counts as a launcher once it may be run, or is the system's.
    On a USB stick every file may be run, so a link to one there says nothing."""
    real = os.path.realpath(path); st = os.stat(real)
    if st.st_uid == 0 and real.startswith(("/usr/", "/var/lib/", "/opt/", "/etc/")):
        return True
    return bool(st.st_mode & stat.S_IXUSR) and (not os.path.islink(path) or real.startswith(os.path.realpath(os.path.expanduser("~")) + "/"))


def ours(path):
    """Is this where launchers live? One from anywhere else has to be allowed first."""
    where = os.path.realpath(os.path.dirname(path))
    places = [folder()] + [os.path.join(d, "applications") for d in [GLib.get_user_data_dir(), *GLib.get_system_data_dirs()]]
    return any(p and where == os.path.realpath(p) for p in places)


def describe(path):
    raw = os.path.basename(path)
    name = shown(raw)
    item = {"name": key(raw), "written": "", "path": path if shown(path) == path else Gio.File.new_for_path(path).get_uri(), "label": name, "kind": "file", "icons": [], "picture": "", "off": False}
    keys = launcher(path)
    if keys and trusted(path):
        program = text(keys, "TryExec")
        item.update(kind="launcher", label=text(keys, "Name", True) or name[:-8], icon=text(keys, "Icon", True), id=name[:-8],
                    startupClass=text(keys, "StartupWMClass"), off=bool(program) and not GLib.find_program_in_path(program))
        return item
    if keys:
        item["kind"] = "untrusted"
    if not os.path.exists(path):                                             # a link to nowhere
        item.update(icons=["inode-symlink", "text-x-generic"], off=True)
        return item
    info = Gio.File.new_for_path(path).query_info("standard::content-type,standard::icon,standard::size,thumbnail::path,thumbnail::is-valid", 0, None)
    kind, icon = info.get_content_type() or "", info.get_icon()
    if info.get_size() == 0 and stat.S_ISREG(os.stat(path).st_mode):         # empty says nothing, its name does
        kind = Gio.content_type_guess(os.path.basename(path), None)[0]
        icon = Gio.content_type_get_icon(kind)
    if os.path.isdir(path):
        item["kind"] = "folder"
        try:
            own = GLib.KeyFile()
            own.load_from_file(os.path.join(path, ".directory"), GLib.KeyFileFlags.NONE)
            item["icons"] = [text(own, "Icon")]
        except GLib.Error:
            pass
        item["icons"] = [i for i in item["icons"] if i] + ["folder"]
        return item
    if isinstance(icon, Gio.ThemedIcon):
        item["icons"] = [n for n in icon.get_names() if not n.endswith("-symbolic")]
    small = info.get_attribute_byte_string("thumbnail::path") if info.get_attribute_boolean("thumbnail::is-valid") else ""
    item["picture"] = small or (path if kind in PICTURES and info.get_size() < 40 << 20 and shown(path) == path else "")
    if item["picture"]:
        item["written"] = str(os.stat(path).st_mtime_ns)
    return item


def listing():
    where, items, mark, growing = folder(), [], "", False
    if where and os.path.isdir(where):
        st = os.stat(where); mark = f"{st.st_dev}:{st.st_ino}"
        for name in os.listdir(where):
            if not name.startswith(".") and not name.endswith("~"):
                try:
                    items.append(describe(os.path.join(where, name)))
                    growing = growing or items[-1]["picture"] and time.time() - os.stat(os.path.join(where, name)).st_mtime < 4
                except (GLib.Error, OSError, UnicodeError):                 # gone again already
                    pass
    items.sort(key=lambda i: (i["kind"] != "folder", GLib.utf8_collate_key_for_filename(i["label"], -1)))
    json.dump({"folder": where, "stamp": mark, "growing": bool(growing), "items": items}, sys.stdout)


def started():
    """What starts over the bus is only a message until the bus has it."""
    try:
        Gio.bus_get_sync(Gio.BusType.SESSION, None).flush_sync(None)
    except GLib.Error:
        pass


def start(path):
    if not os.path.exists(path):
        raise Trouble(f"it points to {os.readlink(path)}, which is gone" if os.path.islink(path) else "it is gone")
    keys = launcher(path)
    if not keys or not trusted(path):
        Gio.AppInfo.launch_default_for_uri(Gio.File.new_for_path(path).get_uri(), None)
        return
    if text(keys, "Type") == "Link":
        Gio.AppInfo.launch_default_for_uri(address(keys), None)
        return
    program, where = text(keys, "TryExec"), text(keys, "Path")
    if program and not GLib.find_program_in_path(program):
        raise Trouble(f"{os.path.basename(program)} is not installed")
    if where and not os.path.isdir(where):
        raise Trouble(f"its folder is gone: {where}")
    try:
        app = Gio.DesktopAppInfo.new_from_filename(path)
    except TypeError:
        app = None
    if not app:
        raise Trouble("its program is not installed")
    app.launch_uris([], None)


def free(where, name, whole=False):
    """A name nobody has in this folder: name, name 2, name 3 ... `whole`: it has no ending, as with a folder."""
    def taken(n):
        return os.path.lexists(os.path.join(where, n))
    if not taken(name):
        return name
    stem, ext = (name, "") if whole else os.path.splitext(name)
    if stem.endswith(".tar"):
        stem, ext = stem[:-4], ".tar" + ext
    counted, n = re.fullmatch(r"(.+) \d\d?", stem), 2
    if counted and taken(counted[1] + ext):                                 # a number of ours, not one that belongs to the name
        stem = counted[1]
    while taken(f"{stem} {n}{ext}"):
        n += 1
    return f"{stem} {n}{ext}"


def proper(name):
    name = name.strip()
    if not name or name in (".", "..") or "/" in name or "\0" in name or len(os.fsencode(name)) > 255:
        raise Trouble("a file cannot have this name")
    return name


def rename(path, name):
    keys = launcher(path)
    if keys and trusted(path):                                              # what one sees of a launcher is the name inside it
        name = " ".join(name.split())
        if not name:
            raise Trouble("a launcher needs a name")
        there = keys.get_keys(ENTRY)[0]
        for lang in GLib.get_language_names():
            if f"Name[{lang}]" in there:
                keys.set_locale_string(ENTRY, "Name", lang, name)
        keys.set_string(ENTRY, "Name", name)
        if text(keys, "URL"):
            keys.set_string(ENTRY, "URL", address(keys))
        fd, new = tempfile.mkstemp(prefix=".", suffix=".new", dir=os.path.dirname(path))
        try:
            with open(fd, "w", encoding="utf-8") as f:
                f.write(keys.to_data()[0])
            os.chmod(new, stat.S_IMODE(os.stat(path).st_mode) | 0o100)          # one of the system's is trusted without it, ours is not
            os.replace(new, path)
        except BaseException:
            os.unlink(new)
            raise
        return os.path.basename(path)
    name, where = proper(name), os.path.dirname(path)
    if name != os.path.basename(path):
        if os.path.lexists(os.path.join(where, name)):
            raise Trouble(f"there is a {name} already")
        os.rename(path, os.path.join(where, name))
    return name


def is_tree(path):
    return os.path.isdir(path) and not os.path.islink(path)


def copy_one(path, to, **how):
    try:
        return shutil.copy2(path, to, **how)
    except OSError as e:                                                    # copytree would go on through a full disk
        raise Trouble(f"{shown(os.path.basename(path))}: {words(e)}") from e


def wipe(path):
    if is_tree(path):
        shutil.rmtree(path)
    elif os.path.lexists(path):
        os.unlink(path)


def drop(part):
    """Deletes what we made ourselves, also folders that say one may not."""
    if is_tree(part):
        for d, _, _ in os.walk(part):
            os.chmod(d, 0o700)
    wipe(part)


def bring(path, where, name):
    """A whole copy under this name, or none at all."""
    part = os.path.join(where, f".entropy-{os.getpid()}.part")
    try:
        if is_tree(path):
            shutil.copytree(path, part, symlinks=True, copy_function=copy_one)
        else:
            shutil.copy2(path, part, follow_symlinks=False)
        name = free(where, name, is_tree(path))
        os.rename(part, os.path.join(where, name))
    except BaseException:
        drop(part)
        raise
    return name


def leftovers(where):
    """Halves of copies whose process was killed."""
    for name in os.listdir(where):
        m = re.fullmatch(r"\.entropy-(\d+)\.part", name)
        if m and not os.path.exists(f"/proc/{m[1]}"):
            drop(os.path.join(where, name))


def outlive(work):
    """In a process of its own: a shell that starts anew kills its helpers, and a big copy should not end with it."""
    child = os.fork()
    if child:
        signal.signal(signal.SIGTERM, lambda *_: os.kill(child, signal.SIGTERM))
        os._exit(os.waitstatus_to_exitcode(os.waitpid(child, 0)[1]) & 255)
    os.setsid()
    return work()


def deletable(path):
    """May we delete all of it? Asked before, so that a half deleted folder is never the answer."""
    return all(os.access(d, os.W_OK | os.X_OK) for d in [os.path.dirname(path)] + [d for d, _, _ in os.walk(path) if is_tree(path)])


def take(how, where, paths):
    if not where or not os.path.isdir(where):
        raise Trouble("there is no desktop folder")
    leftovers(where)

    def one(path):
        path = os.path.normpath(path)
        real, inside = os.path.realpath(path), os.path.realpath(where)
        if how != "link" and is_tree(path) and os.path.commonpath([real, inside]) == real:
            raise Trouble("a folder does not fit into itself")
        if how == "move" and os.path.realpath(os.path.dirname(path)) == inside:
            return None
        os.lstat(path)
        name, launches = os.path.basename(path) or "system", bool(launcher(path)) and not os.path.islink(path)
        may = launches and ours(path) and trusted(path)
        if how == "link":
            name = free(where, name, is_tree(path))
            os.symlink(path, os.path.join(where, name))
            return name
        moved = False
        if how == "move":
            name = free(where, name, is_tree(path))
            try:
                os.rename(path, os.path.join(where, name)); moved = True
            except OSError as e:
                if e.errno != errno.EXDEV:
                    raise
        if not moved:
            name = bring(path, where, name)
        if launches:                                                        # a stick or an archive must not say that it may run
            to = os.path.join(where, name); mode = stat.S_IMODE(os.stat(to).st_mode)
            os.chmod(to, mode | 0o100 if may else mode & ~0o111)
        if how == "move" and not moved:
            try:
                if not deletable(path):
                    raise PermissionError
                wipe(path)
            except OSError:
                late.append((os.path.basename(path), "it is copied, but the old one cannot be deleted"))
        return name
    late = []
    names, bad = each(paths, one)
    return names, bad + late


def paths_of(uris):
    out = [Gio.File.new_for_uri(u).get_path() for u in uris if u and not u.startswith("#")]
    if None in out:
        raise Trouble("only files of this computer")
    return out


def local(path):
    return paths_of([path])[0] if path.startswith("file://") else path


def paste(where):
    def get(kind):
        return subprocess.run(["wl-paste", "-n", "-t", kind], capture_output=True, text=True, timeout=5).stdout
    kinds = subprocess.run(["wl-paste", "-l"], capture_output=True, text=True, timeout=5).stdout.split("\n")
    if "text/uri-list" not in kinds:
        return [], []
    cut = "application/x-kde-cutselection" in kinds and get("application/x-kde-cutselection").strip() == "1"
    return take("move" if cut else "copy", where, paths_of([u.strip() for u in get("text/uri-list").split("\n")]))


def main(what="", *a):
    names, bad = None, []
    if what in ("open", "apps", "copy", "trash", "allow"):
        a = [local(path) for path in a]
    if what == "list":
        listing()
    elif what == "open":
        bad = each(a, start)[1]
        started()
    elif what == "apps":
        kind = Gio.File.new_for_path(a[0]).query_info("standard::content-type", 0, None).get_content_type()
        seen, out = set(), []
        for app in [Gio.AppInfo.get_default_for_type(kind, False), *Gio.AppInfo.get_recommended_for_type(kind), *Gio.AppInfo.get_all_for_type(kind)]:
            if app and app.get_id() and app.get_id() not in seen and app.should_show():
                seen.add(app.get_id()); out.append({"id": app.get_id(), "name": app.get_display_name()})
        json.dump(out, sys.stdout)
    elif what == "with":
        Gio.DesktopAppInfo.new(a[0]).launch_uris([Gio.File.new_for_path(local(p)).get_uri() for p in a[1:]], None)
        started()
    elif what == "rename":
        names, bad = each([local(a[0])], lambda path: rename(path, a[1]))
    elif what == "folder":
        where = folder()
        if not where:
            raise Trouble("there is no desktop folder")
        names = [free(where, proper(a[0]), True)]
        os.makedirs(os.path.join(where, names[0]))
    elif what == "take":
        urls = json.load(sys.stdin)
        names, bad = outlive(lambda: take(a[0], local(a[1]), paths_of(urls)))
    elif what == "copy":
        subprocess.run(["wl-copy", "-t", "text/uri-list"], input="\r\n".join(Gio.File.new_for_path(p).get_uri() for p in a) + "\r\n", text=True, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)   # it stays to serve the clipboard, and must not hold our pipe
    elif what == "paste":
        names, bad = outlive(lambda: paste(a[0]))
    elif what == "trash":
        bad = each(a, lambda path: Gio.File.new_for_path(path).trash(None))[1]
    elif what == "allow":
        if not trusted(a[0]):
            if os.path.islink(a[0]) and os.stat(a[0]).st_mode & stat.S_IXUSR:
                raise Trouble("it is on another disk; copy it here first")
            os.chmod(a[0], os.stat(a[0]).st_mode | stat.S_IXUSR)
    else:
        print(__doc__)
        return 2
    if names:
        try:
            json.dump([key(n) for n in names], sys.stdout)
            sys.stdout.flush()
        except BrokenPipeError:                                             # the shell that asked is gone
            sys.stdout = open(os.devnull, "w")
    if bad:
        tell(bad)
    return 1 if bad else 0


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))                   # so that half a copy is taken away again
    try:
        sys.exit(main(*sys.argv[1:]))
    except MISTAKES as e:
        tell([("", words(e))])
        sys.exit(1)
