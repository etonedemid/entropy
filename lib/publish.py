# Author: etonedemid
"""./forge publish: which packages go out, how they are signed, and what is believed of GitHub. lib/stage-publish.sh starts it
twice: `plan` says what has to be built, `go` signs and uploads it. `key` makes and changes the key.

Whoever gets into the account on GitHub can change everything there but a signature. So nothing from there counts before its signature is
checked, a signed list names the release it belongs to, and the folder of the key remembers the list that went out last."""
import argparse
import concurrent.futures
import datetime
import email.utils
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time
from collections import namedtuple
from compression import zstd

LIST = "entropy-updates"
PARTS = (f"{LIST}.db", f"{LIST}.files", "contents.tsv", "kept.tsv")        # each has a signature beside it
KEEP, KEEP_LEAST = 30, 7                                                    # days that a package stays after the last list that named it
MOST = int(os.environ.get("ENTROPY_RELEASE_HOLDS", 1000))                   # files that fit into one release
WAIT = 14                                                                   # days that computers get to hear of the next key
SOURCE = ("pkgs", "lib", "art", "config", "forge", "entropy.conf", "LICENSE", "CREDITS", "licenses")

TAG, NAME, FPR, SHA = r"\d{4}-\d\d-\d\d-[1-9]\d{0,3}", r"[a-z0-9][a-z0-9+_-]*", r"[0-9A-F]{40}", r"[0-9a-f]{64}"
VER, REL = r"(?:\d+:)?[0-9A-Za-z._+]+", r"\d+(?:\.\d+)?"
HEAD = re.compile(rf"# ({TAG})\t([0-9a-f]{{40}}|-)\t({FPR}(?:,{FPR})*)", re.A)
ROW = re.compile(rf"({NAME})\t({VER}-{REL})\t({SHA})\t(-|[0-9.]{{1,20}})\t([0-9A-Za-z.:_+-]+)\t({FPR})\t({SHA})", re.A)
GONE = re.compile(rf"({NAME})\t({VER}-{REL})\t-", re.A)
NO_SOURCE = re.compile(r"/__pycache__/|\.pyc$|\.o$|/pkgs/[^/]+/src/build/")          # what source_sum in lib/here.sh leaves out
KEPT = re.compile(r"([0-9A-Za-z.:_+-]+)\t(\d{4}-\d\d-\d\d)", re.A)
PACKAGE = re.compile(rf"({NAME})-({VER}-{REL})-(any|x86_64)\.pkg\.tar\.zst", re.A)

Row = namedtuple("Row", "name version sum qt file key sha")
Asset = namedtuple("Asset", "id sha when")


class Stop(Exception):
    pass


def color(code, text, to):
    return f"\x1b[{code}m{text}\x1b[0m" if to.isatty() else text


def say(text):
    print(color("38;2;224;20;20", "▚ " + text, sys.stdout), flush=True)


def note(text):
    print(color("2", "  " + text, sys.stdout), flush=True)


def run(*words, **more):
    p = subprocess.run([str(w) for w in words], stdin=subprocess.DEVNULL, capture_output=True, text=True, **more)
    if p.returncode:
        raise Stop(f"{words[0]} {words[1] if len(words) > 1 else ''}: {(p.stderr.strip() or p.stdout.strip() or f'it ended with {p.returncode}').splitlines()[-1]}")
    return p.stdout


def digest(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def newer(a, b):
    return int(run("vercmp", a, b)) > 0


def clock():
    return datetime.datetime.fromtimestamp(time.time(), datetime.timezone.utc)


def tag_order(tag):
    day, n = tag.rsplit("-", 1)
    return day, int(n)


def member(package, path):
    p = subprocess.run(["bsdtar", "-xOf", package, path], stdin=subprocess.DEVNULL, capture_output=True, text=True)
    return p.stdout.strip() if p.returncode == 0 else ""


def highest(versions):
    top = ""
    for x in versions:
        top = x if not top or newer(x, top) else top
    return top


def files_of(package):
    """What lies beside a package in the release that has them all."""
    name, version, _ = PACKAGE.fullmatch(package).groups()
    return {package, f"{package}.sig", f"{name}-{version}-source.tar.zst"}


# ---- the keys -----------------------------------------------------------------------------------------------------------

RINGS = {"entropy.gpg", "entropy-trusted", "entropy-revoked"}


class Keys:
    """The folder with the private halves, and the package that brings computers the public ones. The first that is not revoked signs."""
    def __init__(self, home, pkgs):
        self.home, self.pkgs, self.rings = home, pkgs, f"{pkgs}/entropy-keyring/files/usr/share/pacman/keyrings"
        self.env = {**os.environ, "GNUPGHOME": home, "LC_ALL": "C.UTF-8"}
        self.all = self.fingerprints("--list-secret-keys", "sec") if os.path.isdir(home) else []
        self.revoked = [x.strip() for x in self.read("entropy-revoked").splitlines() if x.strip()]
        self.trusted = [x.split(":")[0] for x in self.read("entropy-trusted").splitlines() if x.strip()]
        # In the order that the package got them: when a key was made, the clock may have been wrong.
        self.good = sorted((x for x in self.all if x not in self.revoked), key=lambda x: self.trusted.index(x) if x in self.trusted else len(self.trusted))
        self.lost = [x for x in self.trusted if x not in self.all]
        self.extra = sorted(set(os.listdir(self.rings)) - RINGS - {".new"}) if os.path.isdir(self.rings) else []

    def read(self, name):
        path = f"{self.rings}/{name}"
        return open(path).read() if os.path.exists(path) else ""

    def handed_out(self):
        """Does the package have the keys as they are in the folder? Not when that was cut off."""
        return self.good == self.trusted and set(self.all) <= set(self.public()) and set(os.listdir(self.rings)) == RINGS

    def check(self):
        if self.lost:
            raise Stop(f"entropy-keyring has a key whose private half is not in {self.home}: bring that folder back")
        if self.extra:
            raise Stop(f"{self.rings}/{self.extra[0]} would go into entropy-keyring: take it away first")

    def fingerprints(self, *what):
        *words, kind = what
        found, made = [], None
        for line in run("gpg", "--batch", "--with-colons", *words, env=self.env).splitlines():
            x = line.split(":")
            if x[0] == kind:
                made = int(x[5] or 0)
            elif x[0] == "fpr" and made is not None:
                found.append((made, len(found), x[9]))
                made = None
        return [x for *_, x in sorted(found)]

    def public(self):
        path = f"{self.rings}/entropy.gpg"
        return self.fingerprints("--show-keys", path, "pub") if os.path.exists(path) and os.path.getsize(path) else []

    def make(self):
        os.makedirs(self.home, mode=0o700, exist_ok=True)
        os.chmod(self.home, 0o700)
        had = {*self.all, *self.trusted, *self.revoked}
        run("gpg", "--batch", "--quiet", "--passphrase", "", "--quick-gen-key", f"Entropy releases {len(had) + 1}" if had else "Entropy releases",
            "ed25519", "sign", "never", env=self.env)

    def hand_out(self, refuse=()):
        """The public halves into the package. A revoked one stays in it: pacman has to know which key it is told to refuse. What is refused gets
        there first, so that a cut in the middle can be told from a key that was never switched."""
        now = Keys(self.home, self.pkgs)
        if now.revoked:                 # its private half may have been thrown away
            subprocess.run(["gpg", "--batch", "--quiet", "--import", f"{self.rings}/entropy.gpg"], capture_output=True, env=self.env)
        public = subprocess.run(["gpg", "--batch", "--export", *dict.fromkeys([*now.all, *now.revoked])], capture_output=True, check=True, env=self.env).stdout
        os.makedirs(self.rings, exist_ok=True)
        for name, what in (("entropy-revoked", "".join(f"{x}\n" for x in (*now.revoked, *refuse)).encode()),
                           ("entropy-trusted", "".join(f"{x}:4:\n" for x in now.good if x not in refuse).encode()), ("entropy.gpg", public)):
            with open(f"{self.rings}/.new", "wb") as f:
                f.write(what)
            os.replace(f"{self.rings}/.new", f"{self.rings}/{name}")
        self.__init__(self.home, self.pkgs)

    def sign(self, path):
        run("gpg", "--batch", "--quiet", "--yes", "--local-user", self.good[0], "--detach-sign", "--output", f"{path}.sig", path, env=self.env)

    def signed(self, path, by=()):
        """Is PATH signed, once, by a key of ours that is not revoked? BY: or by one of these."""
        p = subprocess.run(["gpg", "--batch", "--status-fd", "1", "--verify", f"{path}.sig", path], stdin=subprocess.DEVNULL, capture_output=True, text=True, env=self.env)
        said = [x.split()[1:] for x in p.stdout.splitlines() if x.startswith("[GNUPG:] ")]
        valid = [x[-1] for x in said if x[0] == "VALIDSIG"]
        return p.returncode == 0 and len(valid) == 1 and valid[0] in (*self.good, *by) and sum(x[0] == "GOODSIG" for x in said) == 1

    def command(self, what, last=None, since=None, at_once=False):
        cut = bool(self.good) and not self.handed_out()
        if cut:
            self.hand_out()
        if what == "first":
            if self.good and not cut:
                raise Stop(f"there is a key already in {self.home}")
            if not cut:
                self.make()
                self.hand_out()
            say(f"The key is in {self.home}")
            note("whoever has that folder can sign updates for every computer with Entropy. Keep a copy of it elsewhere, and show it to nobody")
        elif what == "next":
            if not (cut and len(self.good) == 2):
                if len(self.good) != 1:
                    raise Stop("there is no key yet: ./forge publish key" if not self.good else "the next key is there already: publish, then ./forge publish key switch")
                self.make()
                self.hand_out()
            say("The next key is made. The one of before still signs")
            note(f"publish now, and give computers {WAIT} days to update. Then: ./forge publish key switch")
        else:
            if not (cut and len(self.good) == 1):
                if len(self.good) != 2:
                    raise Stop("there is no next key: ./forge publish key next")
                if not last or self.good[1] not in last.keys:
                    raise Stop("no release has brought the next key to computers yet: ./forge publish first")
                if (clock().date() - since).days < WAIT and not at_once:
                    raise Stop(f"the next key is out since {since}, and a computer that does not update before the switch needs help by hand. "
                               f"Wait until it is out for {WAIT} days. When the key of now is in wrong hands: ./forge publish key switch --now")
                self.hand_out(refuse=self.good[:1])
            say("The next key signs from now on, and the one of before is refused")
            note("the next ./forge publish brings out every package again, signed with it")
            note("a computer that missed the next key says so; /usr/share/doc/entropy-keyring/new-key.txt there has the way on")


# ---- the list -----------------------------------------------------------------------------------------------------------

class List:
    """A list that is out, in FOLDER. Whoever makes one has seen to it that the files can be believed."""
    def __init__(self, folder, tag):
        self.folder, self.tag, self.rows, self.gone, self.kept, self.believed = folder, tag, {}, {}, {}, True
        with open(f"{folder}/contents.tsv") as f:
            first, *lines = f.read().split("\n")[:-1] or [""]
        head = HEAD.fullmatch(first)
        if not head or head[1] != tag:
            raise Stop(f"the list in {tag} belongs to {head[1] if head else 'no release'}: somebody put it there")
        self.commit, self.keys = head[2], head[3].split(",")
        for line in lines:
            if m := ROW.fullmatch(line):
                row = Row(*m.groups())
                made = PACKAGE.fullmatch(row.file)
                if not made or made.group(1, 2) != (row.name, row.version) or row.name in self.rows:
                    raise Stop(f"{tag}: contents.tsv has an odd line for {row.name}")
                self.rows[row.name] = row
            elif m := GONE.fullmatch(line):
                self.gone[m[1]] = m[2]
            else:
                raise Stop(f"{tag}: contents.tsv has a line that cannot be read")
        with open(f"{folder}/kept.tsv") as f:
            for line in f.read().splitlines():
                if line.startswith("#"):
                    continue
                m = KEPT.fullmatch(line)
                if not m or not PACKAGE.fullmatch(m[1]):
                    raise Stop(f"{tag}: kept.tsv has a line that cannot be read")
                self.kept[m[1]] = datetime.date.fromisoformat(m[2])
        self.whole()

    def whole(self):
        """pacman's lists name these very packages, and no others."""
        want = {(r.name, r.version, r.file, r.sha) for r in self.rows.values()}
        for kind in ("db", "files"):
            have = []
            with zstd.open(f"{self.folder}/{LIST}.{kind}") as z, tarfile.open(fileobj=z, mode="r|") as t:
                for m in t:
                    if m.name.endswith("/desc"):
                        x = t.extractfile(m).read().decode().split("\n")
                        have.append(tuple(x[x.index(f"%{k}%") + 1] for k in ("NAME", "VERSION", "FILENAME", "SHA256SUM")))
            if len(have) != len(want) or set(have) != want:
                odd = sorted({x[0] for x in set(have) ^ want}) or ["one twice"]
                raise Stop(f"{self.tag}: {LIST}.{kind} and contents.tsv do not have the same packages: {', '.join(odd)}")


def same(a, b):
    return all(os.path.exists(f"{x}/{p}") for x in (a, b) for p in PARTS) and all(digest(f"{a}/{p}") == digest(f"{b}/{p}") for p in PARTS)


class Memory:
    """The list that went out last from here, in the folder of the key: one memory for each place it can go to."""
    def __init__(self, keys, site):
        self.at = f"{keys.home}/published/{site.word}"

    def last(self):
        if not os.path.isdir(self.at):
            return None
        tags = [x for x in os.listdir(self.at) if re.fullmatch(TAG, x)]
        return List(f"{self.at}/{max(tags, key=tag_order)}", max(tags, key=tag_order)) if tags else None

    def keep(self, tag, folder):
        os.makedirs(self.at, mode=0o700, exist_ok=True)
        new = f"{self.at}/.new"
        shutil.rmtree(new, ignore_errors=True)
        shutil.copytree(folder, new)
        shutil.rmtree(f"{self.at}/{tag}", ignore_errors=True)
        os.rename(new, f"{self.at}/{tag}")
        for x in os.listdir(self.at):
            if x != tag and re.fullmatch(TAG, x):
                shutil.rmtree(f"{self.at}/{x}")
        out = self.keys_out()
        with open(f"{self.at}/keys.new", "w") as f:
            f.writelines(f"{x}\t{out.get(x, tag[:10])}\n" for x in dict.fromkeys([*out, *List(folder, tag).keys]))
        os.replace(f"{self.at}/keys.new", f"{self.at}/keys")

    def keys_out(self):
        """{key: the day of the first list that named it}, as far as this computer knows."""
        path = f"{self.at}/keys"
        return dict(x.split("\t") for x in open(path).read().splitlines()) if os.path.exists(path) else {}

    def since(self, key, last):
        return datetime.date.fromisoformat(self.keys_out().get(key, last.tag[:10] if last else str(clock().date())))


def list_that_is_out(site, keys, last, go_on_from, folder):
    """The list that computers see now, once it has been checked; None before the first one."""
    tag = site.latest()
    if go_on_from and go_on_from != (tag or "none"):
        raise Stop(f"computers see {tag or 'no list'}, not {go_on_from}")
    if not tag:
        if last and not go_on_from:
            raise Stop(f"{last.tag} went out from here, and {site} shows no list. When that is meant: ./forge publish --from none")
        return None
    if not re.fullmatch(TAG, tag):
        raise Stop(f"the latest release of {site} is {tag}, which is no list: computers cannot update. Mark the last list as the latest again")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    site.get(tag, folder)
    if last and tag == last.tag and not same(folder, last.folder):
        raise Stop(f"{tag} is not what went out from here: somebody changed it. Nothing was published")
    # What went out before a switch has the signature of the key that is refused now. It may have been stolen: from another computer such a list
    # counts only when its owner names it, and then for its numbers alone. Every package goes out anew.
    by = keys.revoked if tag in (last and last.tag, go_on_from) else ()
    for part in PARTS:
        there = os.path.exists(f"{folder}/{part}") and os.path.exists(f"{folder}/{part}.sig")
        if not there or not keys.signed(f"{folder}/{part}", by):
            raise Stop(f"{tag} is signed with the key that is refused now. When you published it yourself: ./forge publish --from {tag}"
                       if there and keys.signed(f"{folder}/{part}", keys.revoked) else f"{tag}: {part} is not signed with our key. Nothing was published")
    if last and tag == last.tag:
        return last
    if last and tag_order(tag) < tag_order(last.tag) and not go_on_from:
        raise Stop(f"computers see {tag} again, and {last.tag} was the last from here. To go on from the earlier one: ./forge publish --from {tag}")
    if last and tag_order(tag) > tag_order(last.tag):
        note(f"{tag} was published on another computer")
    live = List(folder, tag)
    live.believed = all(keys.signed(f"{folder}/{part}") for part in PARTS)
    return live


# ---- where it goes: GitHub, or a folder that looks like it ---------------------------------------------------------------

MEANWHILE = "another computer has published meanwhile. Nothing of this one is out: ./forge publish again"


class Folder:
    def __init__(self, path):
        self.path, self.word = f"{path}/releases", "folder-" + hashlib.sha256(path.encode()).hexdigest()[:16]

    def __str__(self):
        return self.path.removesuffix("/releases")

    def latest(self):
        link = f"{self.path}/latest/download"
        return os.path.basename(os.readlink(link)) if os.path.islink(link) else ""

    def tags(self):
        at = f"{self.path}/download"
        return os.listdir(at) if os.path.isdir(at) else []

    def get(self, tag, folder):
        for x in os.listdir(f"{self.path}/download/{tag}"):
            if x.removesuffix(".sig") in PARTS:
                shutil.copy(f"{self.path}/download/{tag}/{x}", folder)

    def files(self):
        at = f"{self.path}/download/packages"
        return {x: Asset(x, digest(f"{at}/{x}"), datetime.datetime.fromtimestamp(os.stat(f"{at}/{x}").st_mtime, datetime.timezone.utc).date())
                for x in (os.listdir(at) if os.path.isdir(at) else [])}

    def fetch(self, names, folder):
        for x in names:
            if os.path.exists(f"{self.path}/download/packages/{x}"):
                shutil.copy(f"{self.path}/download/packages/{x}", folder)

    def put(self, files):
        os.makedirs(f"{self.path}/download/packages", exist_ok=True)
        for x in files:
            shutil.copy(x, f"{self.path}/download/packages/")

    def drop(self, assets):
        for a in assets:
            os.unlink(f"{self.path}/download/packages/{a.id}")

    def show(self, tag, folder, notes, before):
        if self.latest() != before:
            raise Stop(MEANWHILE)
        os.makedirs(f"{self.path}/latest", exist_ok=True)
        shutil.copytree(folder, f"{self.path}/download/{tag}")
        new = f"{self.path}/latest/.new"
        if os.path.lexists(new):
            os.unlink(new)
        os.symlink(f"../download/{tag}", new)
        os.rename(new, f"{self.path}/latest/download")


class GitHub:
    def __init__(self, repo):
        self.repo, self.word = repo, repo.replace("/", "_")
        said = self.ask("", "--include")
        if said is None:
            raise Stop(f"GitHub has no {repo}, or gh is not signed in")
        # The day is in the name of a list and decides which packages go. A clock that is wrong would delete them, and block the next lists.
        if not (when := re.search(r"^date: (.+?)\r?$", said, re.M | re.I)):
            raise Stop("GitHub did not say what time it is")
        if abs((email.utils.parsedate_to_datetime(when[1]) - clock()).total_seconds()) > 3600:
            raise Stop(f"this computer's clock says {clock():%Y-%m-%d %H:%M} UTC, and GitHub's {when[1]}: set it right first")

    def __str__(self):
        return self.repo

    def ask(self, path, *more, repo="", nothing=("404",)):
        """What GitHub's API says, or None where there is nothing. Any other trouble stops us: no answer is not the answer `nothing there`."""
        p = subprocess.run(["gh", "api", f"repos/{repo or self.repo}{path}", *more], stdin=subprocess.DEVNULL, capture_output=True, text=True)
        if p.returncode == 0:
            return p.stdout
        if any(f"(HTTP {x})" in p.stderr for x in nothing):
            return None
        raise Stop(f"GitHub: {(p.stderr.strip() or 'no answer').splitlines()[-1]}")

    def latest(self):
        return (self.ask("/releases/latest", "--jq", ".tag_name") or "").strip()

    def releases(self):
        return [x.split("\t") for x in (self.ask("/releases?per_page=100", "--paginate", "--jq", ".[] | [.id, .draft, .tag_name] | @tsv") or "").splitlines()]

    def tags(self):
        return [tag for _, draft, tag in self.releases() if draft == "false"]

    def get(self, tag, folder):
        run("gh", "release", "download", tag, "-R", self.repo, "-D", folder, *(w for p in PARTS for x in (p, f"{p}.sig") for w in ("--pattern", x)))

    def files(self):
        number = self.ask("/releases/tags/packages", "--jq", ".id")
        if not number:
            return {}
        said = self.ask(f"/releases/{number.strip()}/assets?per_page=100", "--paginate", "--jq", '.[] | [.id, .state, .created_at, (.digest // "-"), .name] | @tsv')
        found = {}
        for line in (said or "").splitlines():
            number, state, when, sha, name = line.split("\t")
            found[name] = Asset(number, sha.removeprefix("sha256:") if state == "uploaded" else "cut off", datetime.date.fromisoformat(when[:10]))
        return found

    def put(self, files):
        if self.ask("/releases/tags/packages", "--jq", ".id") is None:
            run("gh", "release", "create", "packages", "-R", self.repo, "--prerelease", "--latest=false", "--title", "Packages",
                "--notes", "Every package, with its signature. The list of them is in the latest release.")
        for i in range(0, len(files), 40):
            run("gh", "release", "upload", "packages", "-R", self.repo, *files[i:i + 40])

    def fetch(self, names, folder):
        subprocess.run(["gh", "release", "download", "packages", "-R", self.repo, "-D", folder, *(w for x in names for w in ("--pattern", x))],
                       stdin=subprocess.DEVNULL, capture_output=True)

    def drop(self, assets):
        for a in assets:
            self.ask(f"/releases/assets/{a.id}", "--method", "DELETE")

    def show(self, tag, folder, notes, before):
        for number, draft, old in self.releases():
            if draft == "true" and re.fullmatch(TAG, old):       # one that was cut off, which nobody but us has seen
                self.ask(f"/releases/{number}", "--method", "DELETE")
        run("gh", "release", "create", tag, "-R", self.repo, "--draft", "--title", tag, "--notes-file", notes, *(f"{folder}/{x}" for x in sorted(os.listdir(folder))))
        # By its number: a draft may have the tag of a release that another computer shows by now. GitHub refuses the second one then.
        mine = [number for number, draft, name in self.releases() if draft == "true" and name == tag]
        if self.latest() != before or len(mine) != 1:
            raise Stop(MEANWHILE)
        if self.ask(f"/releases/{mine[0]}", "--method", "PATCH", "-F", "draft=false", "-f", "make_latest=true", "--jq", ".tag_name") is None:
            raise Stop(MEANWHILE)
        for wait in (0, 1, 2, 4, 8):
            time.sleep(wait)
            if self.latest() == tag:
                return
        raise Stop(f"GitHub took {tag}, and shows {self.latest() or 'nothing'} as the latest release")


# ---- nothing of this computer ---------------------------------------------------------------------------------------------

def private_words(here):
    # Every address that git has: this repository may have one of GitHub's, which hides the owner's own.
    mail = [x for x in subprocess.run(["git", "-C", here, "config", "--get-all", "user.email"], capture_output=True, text=True).stdout.split() if not x.endswith("@users.noreply.github.com")]
    host = os.uname().nodename
    odd = len(host) >= 5 and not re.match(r"entropy|arch|cachyos|localhost$", host.lower())        # else half of the system says it
    # own/ is in no repository. Its list has a name a line: of programs, services and other things that only this computer has.
    try:
        with open(f"{here}/own/words") as f:
            own = f.read().splitlines()
    except FileNotFoundError:
        own = []
    return [x for x in (os.environ.get("HOME", "").rstrip("/"), host if odd else "", *mail, *own) if len(x) > 3]


def names_private(archive, words, look):
    """The files in ARCHIVE that name one of WORDS: in their path, their link, their owner, or their text, packed once more or not."""
    name = os.path.basename(archive)
    look = f"{look}/{name}"
    os.makedirs(look)
    small = [w.encode() for w in words]
    shapes = small + [w.encode(c) for w in words for c in ("utf-16-le", "utf-16-be")]
    longest = max(map(len, shapes), default=0)

    def said(stream):
        rest = b""
        while part := stream.read(1 << 20):
            block = rest + part
            if any(s in block for s in shapes):
                return True
            rest = block[-longest:]
        return False

    listed = subprocess.run(["bsdtar", "-tvf", archive], capture_output=True, check=True).stdout.splitlines()
    found = {line.decode(errors="replace") for line in listed if any(w in line or b" " + w.lstrip(b"/") in line for w in small)}
    subprocess.run(["bsdtar", "--no-same-owner", "-xf", archive, "-C", look], check=True, stderr=subprocess.DEVNULL)
    for at, folders, files in os.walk(look):
        for x in folders:
            os.chmod(f"{at}/{x}", 0o755)
        for x in files:
            path = f"{at}/{x}"
            if os.path.islink(path) or not os.path.isfile(path):
                continue
            os.chmod(path, 0o644)
            with open(path, "rb") as f:
                first = f.read(6)
                f.seek(0)
                bad = said(f)
            if not bad and first.startswith((b"\x1f\x8b", b"\xfd7zXZ\0", b"BZh", b"\x28\xb5\x2f\xfd", b"PK\3\4")):
                for words_ in (["bsdcat", path], ["bsdtar", "-xOf", path], ["bsdtar", "-tvf", path]):
                    with subprocess.Popen(words_, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as p:
                        bad = bad or said(p.stdout)
                        p.stdout.close()
            if bad:
                found.add(path[len(look):])
    shutil.rmtree(look)
    return [f"{name}: {x}" for x in sorted(found)]


def nothing_private(files, here, look):
    words = private_words(here)
    shutil.rmtree(look, ignore_errors=True)
    os.makedirs(look)
    with concurrent.futures.ProcessPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        bad = [x for some in pool.map(names_private, files, [words] * len(files), [look] * len(files)) for x in some]
    shutil.rmtree(look)
    if bad:
        for x in bad[:40]:
            note(x)
        raise Stop("these files name something of this computer; nothing was published")


# ---- what goes ----------------------------------------------------------------------------------------------------------

def ours(o, site, keys, file):
    """Is FILE, from the release that has the packages, the package that its name says, and signed by us? A key that is refused now counts, too:
    what it signed went to computers."""
    look, m = f"{o.out}/unknown", PACKAGE.fullmatch(file)
    shutil.rmtree(look, ignore_errors=True)
    os.makedirs(look)
    site.fetch([file, f"{file}.sig"], look)
    if not all(os.path.exists(f"{look}/{x}") for x in (file, f"{file}.sig")) or not keys.signed(f"{look}/{file}", (*keys.all, *keys.revoked)):
        return False
    said = subprocess.run(["bsdtar", "-xOf", f"{look}/{file}", ".PKGINFO"], stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace").stdout
    return re.findall(r"^(?:pkgname|pkgver) = (.+)$", said, re.M) == [m[1], m[2]]


def number(o, site, keys, package, lists, pool, built):
    """The version PACKAGE goes out with: above all that computers can have of it. LISTS are the one that is out and the last from here. A file
    that no list knows was left by a publishing that was cut off, or somebody put it there, and counts only with our signature."""
    name, version, mine = package["name"], package["ver"], os.path.basename(built) if built else ""
    now = f"{version}-{package['rel']}"
    named = [x.rows[name].file for x in lists if name in x.rows] + [y for x in lists for y in x.kept if PACKAGE.fullmatch(y)[1] == name]
    top, odd = highest([PACKAGE.fullmatch(x)[2] for x in named] + [x.gone[name] for x in lists if name in x.gone]), ""
    for file in pool:
        m = PACKAGE.fullmatch(file)
        if not m or m[1] != name or top and not newer(m[2], top) or file == mine and pool[file].sha == digest(built):
            continue
        if ours(o, site, keys, file):
            top, odd = m[2], file
        else:
            note(f"{file} in the release that has the packages is not ours, and does not count")
    if not top or newer(now, top):
        return now
    if version != top.rsplit("-", 1)[0]:
        raise Stop(f"{name}: its version {version} is older than the {top} that is out" + (f". No list knows {odd}: when it is not yours, delete it" if odd else
                   "".join(f". When the release {x.tag} is not yours, delete it" for x in lists if not x.believed)))
    return f"{version}-{int(top.rsplit('-', 1)[1].split('.')[0]) + 1}"


def built_file(repo, name, version, sum_, qt):
    """The file of the package, when it was made of what its folder has now and for the Qt of the tools."""
    for arch in ("any", "x86_64"):
        path = f"{repo}/{name}-{version}-{arch}.pkg.tar.zst"
        if os.path.exists(path) and member(path, f"usr/share/entropy/source.d/{name}") == sum_ and member(path, f"usr/share/entropy/rebuild/{name}/qt") in ("", qt):
            return path
    return ""


def plan(o, site, keys, live, last, packages):
    pool, change, raised, lists = site.files(), [], [], [x for x in (live, last) if x]
    real = not (o.dry_run or o.to)
    if real and live and not o.go_on_from:
        goes_on_from(o, live)
    for p in packages:
        row = live.rows.get(p["name"]) if live and live.believed else None
        was = last.rows.get(p["name"]) if last else None
        if row and row.sum == p["sum"] and row.qt in ("-", o.qt) and row.key == keys.good[0] and not (was and newer(was.version, row.version)):
            continue
        version = number(o, site, keys, p, lists, pool, built_file(o.repo, p["name"], f"{p['ver']}-{p['rel']}", p["sum"], o.qt))
        if (rel := version.rsplit("-", 1)[1]) != p["rel"]:
            path = f"{o.pkgs}/{p['name']}/PKGBUILD"
            with open(path) as f:
                text = f.read()
            with open(path, "w") as f:
                f.write(re.sub(r"^pkgrel=.*$", f"pkgrel={rel}", text, count=1, flags=re.M))
            note(f"{p['name']}: pkgrel {p['rel']} -> {rel}")
            raised.append(p["name"])
        change.append({**p, "rel": rel, "version": version, "build": not built_file(o.repo, p["name"], version, p["sum"], o.qt)})
    names = {p["name"] for p in packages}
    gone = sorted(set(live.rows) - names) if live else []
    commit = source_commit(o, site, raised) if real and (change or gone) else "-"
    with open(f"{o.out}/plan.json", "w") as f:
        json.dump({"change": change, "gone": gone, "commit": commit, "live": live.tag if live else ""}, f)
    with open(f"{o.out}/build", "w") as f:
        f.writelines(p["name"] + "\n" for p in change if p["build"])
    if not change and not gone:
        say("Nothing changed since the last release")


def goes_on_from(o, live):
    """What is checked out here has to have all that the last release was built from: else a computer that is behind takes repairs back."""
    git = lambda *words: not subprocess.run(["git", "-C", o.pkgs, *words], stdin=subprocess.DEVNULL, capture_output=True).returncode
    if live.commit == "-" or git("merge-base", "--is-ancestor", live.commit, "HEAD"):
        return
    short = os.path.exists(f"{run('git', '-C', o.pkgs, 'rev-parse', '--path-format=absolute', '--git-common-dir').strip()}/shallow")
    raise Stop(f"{live.tag} was built from the commit {live.commit[:12]}, and what is checked out here does not have it: "
               f"{'git fetch --unshallow' if short else 'git pull'}, then ./forge publish again")


def source_commit(o, site, raised):
    """A release says which commit it was built from. So that commit has to have everything, and has to be where people can read it."""
    top = run("git", "-C", o.pkgs, "rev-parse", "--show-toplevel").strip()
    said = run("git", "-C", top, "status", "--porcelain", "-z", "--untracked-files=all", "--ignored=matching", "--", *(x for x in SOURCE if os.path.exists(f"{top}/{x}")))
    odd = [x for x in said.split("\0") if x and not (x.startswith("!! ") and NO_SOURCE.search("/" + x[3:]))]
    if ignored := [x[3:] for x in odd if x.startswith("!! ")]:
        raise Stop(f"git ignores {ignored[0]}, and it would be in a package: take it away, or let git have it")
    if odd:
        raise Stop(("the new numbers are" if raised else "something is") + " not in git yet: commit and push, then ./forge publish again")
    commit = run("git", "-C", top, "rev-parse", "HEAD").strip()
    if site.ask(f"/commits/{commit}", "--jq", ".sha", repo=o.source, nothing=("404", "409", "422")) is None:
        raise Stop(f"{o.source} does not have the commit {commit[:12]} yet: push it, then ./forge publish again")
    return commit


def source_archive(o, package, new):
    """The GPL wants the source beside a program. A package from elsewhere brings what it is made of: its folder, and the archives that it names."""
    word = f"{package['name']}-{package['version']}"
    at = f"{o.out}/source/{word}"
    shutil.rmtree(f"{o.out}/source", ignore_errors=True)
    shutil.copytree(f"{o.pkgs}/{package['name']}", at, symlinks=True)
    for x in ("LICENSE", "CREDITS", *(f"licenses/{f}" for f in sorted(os.listdir(f"{o.here}/licenses")))):
        shutil.copy2(f"{o.here}/{x}", at)
    said = run("bash", "-c", 'startdir=$1; source "$1/PKGBUILD"; printf "%s\\n" "${source[@]}"', "_", at)
    for line in said.splitlines():
        if "://" in line:
            shutil.copy2(f"{o.cache}/{line.split('::')[0] if '::' in line else line.rsplit('/', 1)[1]}", at)
    run("bsdtar", "--zstd", "--uid", "0", "--gid", "0", "--uname", "root", "--gname", "root", "-C", f"{o.out}/source", "-cf", f"{new}/{word}-source.tar.zst", word)


def go(o, site, keys, live, last):
    with open(f"{o.out}/plan.json") as f:
        todo = json.load(f)
    change, gone = todo["change"], todo["gone"]
    if not change and not gone:
        return
    if todo["live"] != (live.tag if live else ""):           # the plan was made from another list
        raise Stop(MEANWHILE)
    new, out, lists = (f"{o.out}/{x}" for x in ("new", "out", "list"))
    for x in (new, out, lists):
        shutil.rmtree(x, ignore_errors=True)
        os.makedirs(x)
    pool, files, rows, lists_ = site.files(), {}, dict(live.rows) if live else {}, [x for x in (live, last) if x]
    left = dict(live.gone) if live else {}
    for x, version in {**last.gone, **{x.name: x.version for x in last.rows.values()}}.items() if last and last is not live else ():
        if x not in rows:
            left[x] = highest([version, left.get(x, version)])
    for p in change:
        file = built_file(o.repo, p["name"], p["version"], p["sum"], o.qt)
        if not file or member(file, ".PKGINFO").count(f"\npkgver = {p['version']}\n") != 1:
            raise Stop(f"{p['name']} was not built from what its folder has")
        if not PACKAGE.fullmatch(os.path.basename(file)) or ":" in file:
            raise Stop(f"{os.path.basename(file)}: GitHub would give it another name")
        if number(o, site, keys, p, lists_, pool, file) != p["version"]:
            raise Stop(f"{p['name']} {p['version']} is not newer than what is out")
        files[p["name"]] = file
        left.pop(p["name"], None)
    for name in gone:
        left[name] = rows.pop(name).version
    nothing_private(list(files.values()), o.here, f"{o.out}/look")
    for p in change:
        shutil.copy2(files[p["name"]], new)
        if p["elsewhere"]:
            source_archive(o, p, new)
    nothing_private([f"{new}/{x}" for x in os.listdir(new) if x.endswith("-source.tar.zst")], o.here, f"{o.out}/look")
    for p in change:
        file = f"{new}/{os.path.basename(files[p['name']])}"
        keys.sign(file)
        qt = member(file, f"usr/share/entropy/rebuild/{p['name']}/qt") or "-"
        rows[p["name"]] = Row(p["name"], p["version"], p["sum"], qt, os.path.basename(file), keys.good[0], digest(file))

    day, taken = clock().date(), set(site.tags())
    n = 1 + max((tag_order(x.tag)[1] for x in lists_ if x.tag.startswith(f"{day}-")), default=0)
    while f"{day}-{n}" in taken:
        n += 1
    tag = f"{day}-{n}"
    if live and tag_order(tag) <= tag_order(live.tag):
        raise Stop(f"the clock says {day}, and the last list is from {live.tag[:10]}")

    # The list goes on from the one that is out. pacman wants NAME.db and NAME.db.sig; .files is for pacman -F. As root of a room of its own, so
    # that nobody's name gets into it.
    alone = ("unshare", "--user", "--map-root-user")
    for kind in ("db", "files"):
        if live and live.believed:
            shutil.copy2(f"{live.folder}/{LIST}.{kind}", f"{lists}/{LIST}.{kind}.tar.zst")
        else:
            run("bsdtar", "--zstd", "-cf", f"{lists}/{LIST}.{kind}.tar.zst", "-T", "/dev/null")
    if gone and live.believed:
        run(*alone, "repo-remove", "-q", f"{lists}/{LIST}.db.tar.zst", *gone)
    if change:
        run(*alone, "repo-add", "-q", f"{lists}/{LIST}.db.tar.zst", *(f"{new}/{os.path.basename(x)}" for x in files.values()))
    for kind in ("db", "files"):
        shutil.copyfile(f"{lists}/{LIST}.{kind}.tar.zst", f"{out}/{LIST}.{kind}")
    with open(f"{out}/contents.tsv", "w") as f:
        f.write(f"# {tag}\t{todo['commit']}\t{','.join(keys.good)}\n")
        f.writelines("\t".join(rows[x]) + "\n" if x in rows else f"{x}\t{left[x]}\t-\n" for x in sorted({*rows, *left}))
    named = {r.file for r in rows.values()}
    kept = {x: when for y in reversed(lists_) if y.believed for x, when in y.kept.items()}
    for was in lists_:              # computers may still go by one that is not believed
        kept.update((r.file, day) for r in was.rows.values())
    kept = {x: when for x, when in kept.items() if x not in named}
    # entropy-keyring stays: a computer that was off while the key changed gets the next one from the package that the key of before signed.
    rings = [x for x in pool if (m := PACKAGE.fullmatch(x)) and m[1] == "entropy-keyring" and ours(o, site, keys, x)]
    stays, goes = room(kept, named, pool, {*os.listdir(new)} | {f"{os.path.basename(x)}.sig" for x in files.values()}, day, rings)
    with open(f"{out}/kept.tsv", "w") as f:
        f.write("# files that no list names any more, and the last day that one did\n")       # GitHub takes no empty file
        f.writelines(f"{x}\t{when}\n" for x, when in sorted(stays.items()))
    for part in PARTS:
        keys.sign(f"{out}/{part}")
    List(out, tag)         # what goes out has to stand the look that it gets when it comes back

    lines = []
    for p in change:
        was = live.rows[p["name"]].version if live and p["name"] in live.rows else ""
        lines.append(f"{p['name']} {p['version']}" + (f", was {was}" if was else ""))
    lines += [f"{x} is no longer part of it" for x in gone]
    print("\n".join(lines), flush=True)
    with open(f"{o.out}/notes", "w") as f:
        f.write("\n".join(lines) + "\n" + (f"\nBuilt from https://github.com/{o.source}/tree/{todo['commit']}\n" if todo["commit"] != "-" else ""))
    if o.dry_run:
        say(f"Not uploaded: {new} and {out}")
        return
    if goes:
        site.drop([pool[x] for x in goes])
        note(f"{len(goes)} files are no longer needed")
    mine = sorted(os.listdir(new))
    there = [x for x in mine if x in pool and x not in goes]
    again = [x for x in there if not (x.endswith(".pkg.tar.zst") and pool[x].sha == digest(f"{new}/{x}"))]
    site.drop([pool[x] for x in again])
    if upload := [f"{new}/{x}" for x in mine if x not in there or x in again]:
        say(f"Uploading {sum(x.endswith('.pkg.tar.zst') for x in upload)} package(s)")
        site.put(upload)
    pool = site.files()
    if bad := [x for x in mine if x not in pool or pool[x].sha not in ("-", digest(f"{new}/{x}"))]:
        raise Stop(f"{bad[0]} did not arrive as it is here. Computers still see the list of before; try again")
    site.show(tag, out, f"{o.out}/notes", live.tag if live else "")
    shutil.rmtree(lists)
    os.makedirs(lists)
    site.get(tag, lists)
    if not same(lists, out):
        raise Stop(f"{tag} is not what went out from here. Look at the releases of {site} before you publish again")
    Memory(keys, site).keep(tag, out)
    say(f"{tag} is out")


def room(kept, named, pool, new, day, always):
    """What stays of the earlier packages, and which files go so that the new ones fit. A file that no list knows was left by a publishing
    that was cut off, or put there by hand: its days count from its upload. ALWAYS stays."""
    for days in (KEEP, KEEP_LEAST):
        old = day - datetime.timedelta(days=days)
        stays = {x: when for x, when in kept.items() if when >= old}
        needed = {y for x in {*stays, *named} for y in files_of(x)} | new | {y for x in always for y in files_of(x)}
        known = {y for x in kept for y in files_of(x)}
        goes = sorted(x for x, a in pool.items() if x not in needed and (x in known or a.when < old))
        if len(pool) - len(goes) + len(new - set(pool)) <= MOST:
            return stays, goes
    raise Stop(f"the release that has the packages holds {len(pool)} files, and {MOST} fit with the new ones")


def main():
    a = argparse.ArgumentParser(prog="publish", allow_abbrev=False)
    a.add_argument("part", choices=("key", "plan", "go"))
    a.add_argument("what", nargs="?")
    a.add_argument("--dry-run", action="store_true")
    a.add_argument("--now", action="store_true")
    a.add_argument("--to", type=os.path.abspath)
    a.add_argument("--from", dest="go_on_from", metavar="TAG")
    o = a.parse_args()
    if o.part == "key" and (o.what not in (None, "next", "switch") or o.dry_run or o.go_on_from or o.now and o.what != "switch"):
        raise Stop("./forge publish key [next|switch [--now]]")
    if o.part != "key" and (o.what or o.now):
        raise Stop(f"./forge publish has no {o.what or '--now'}. For the key: ./forge publish key {o.what or 'switch --now'}")
    e = os.environ
    o.here, o.pkgs, o.repo, o.out, o.cache, o.qt, o.source = (e[x] for x in ("HERE", "PKGS", "REPO", "PUBLISH", "SOURCES", "QT", "OS_SOURCE"))
    keys = Keys(e.get("ENTROPY_KEY") or f"{e.get('XDG_DATA_HOME') or e['HOME'] + '/.local/share'}/entropy-release-key", o.pkgs)
    keys.check()
    if o.part == "key" and o.what != "switch":
        return keys.command(o.what or "first")
    if not keys.good:
        raise Stop("there is no key to sign with yet: ./forge publish key")
    if o.part != "key" and not keys.handed_out():
        raise Stop(f"entropy-keyring does not have the keys as they are in {keys.home}: ./forge publish key  brings them in")
    site = Folder(o.to) if o.to else GitHub(e["OS_UPDATES"])
    memory = Memory(keys, site)
    last = memory.last()
    os.makedirs(o.out, exist_ok=True)
    try:
        live = list_that_is_out(site, keys, last, o.go_on_from, f"{o.out}/now")
    except Stop:                        # a switch cannot wait until what somebody did there is put right
        if o.part != "key" or not last or not o.now:
            raise
        live = None
    newest = max((x for x in (live, last) if x), key=lambda x: tag_order(x.tag), default=None)
    if o.part == "key":
        if live and len(keys.good) == 2 and keys.good[1] in newest.keys and keys.good[1] not in live.keys and not o.now:
            raise Stop(f"computers see {live.tag}, which does not have the next key yet: ./forge publish first")
        return keys.command("switch", newest, memory.since(keys.good[-1], newest), o.now)
    if live and keys.good[0] not in live.keys and o.go_on_from:
        raise Stop(f"{live.tag} is from before the key {keys.good[0][-16:]}, so computers with it would take nothing more. Send them back to a later list")
    if newest and keys.good[0] not in newest.keys:
        raise Stop(f"computers with {newest.tag} do not take what the key {keys.good[0][-16:]} signs: git pull, then ./forge publish again")
    if o.part == "go":
        return go(o, site, keys, live, last)
    packages = [dict(zip(("name", "sum", "ver", "rel", "elsewhere"), x.split("\t"))) for x in sys.stdin.read().splitlines()]
    for p in packages:
        if not (re.fullmatch(NAME, p["name"], re.A) and re.fullmatch(SHA, p["sum"]) and re.fullmatch(VER, p["ver"], re.A) and re.fullmatch(REL, p["rel"], re.A)):
            raise Stop(f"{p['name']}: its PKGBUILD has an odd pkgver or pkgrel")
        p["elsewhere"] = p["elsewhere"] == "1"
    return plan(o, site, keys, live, last, packages)


if __name__ == "__main__":
    try:
        main()
    except Stop as stop:
        print(color("31", f"✗ {stop}", sys.stderr), file=sys.stderr, flush=True)
        sys.exit(1)
