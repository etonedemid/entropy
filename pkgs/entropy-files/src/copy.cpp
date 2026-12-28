// Author: etonedemid
#include "copy.hpp"
#include <algorithm>
#include <limits>
#include <poll.h>
#include <linux/magic.h>
#include <sys/statfs.h>
#include <sys/xattr.h>

using namespace entropy;

namespace desk {

volatile std::sig_atomic_t stopped = 0;

std::unexpected<Error> why(int code) { return std::unexpected(Error{std::generic_category().message(code), code}); }

namespace {

constexpr int changing = -1;                        // the code of "it changes while it is copied": worth another try
constexpr int deepest = 900;                        // folders in folders; each holds two descriptors and a bit of the stack
constexpr std::size_t most = 5'000'000;             // files in one folder
constexpr std::size_t name_room = 255;
constexpr const char *in_the_way = "half a copy lies there and cannot be deleted";

std::unexpected<Error> stop() { return std::unexpected(Error{"stopped", was_stopped}); }
std::unexpected<Error> say(std::string text, int code = 0) { return std::unexpected(Error{std::move(text), code}); }

bool taken(const Fd &where, const std::string &name) { return status_at(where.get(), name, false).has_value(); }

// "a.tar.gz" is "a" and ".tar.gz"; a dot in front makes no ending.
std::pair<std::string, std::string> split(const std::string &name) {
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || name.find_first_not_of('.') >= dot) return {name, ""};
    std::string stem = name.substr(0, dot), end = name.substr(dot);
    if (stem.ends_with(".tar")) stem.resize(stem.size() - 4), end.insert(0, ".tar");
    return {std::move(stem), std::move(end)};
}

// "a 2" without its number, or "" where there is none.
std::string uncounted(const std::string &stem) {
    const std::size_t space = stem.rfind(' ');
    if (space == std::string::npos || space == 0 || stem.contains('\n')) return {};
    const std::string_view digits = std::string_view(stem).substr(space + 1);
    return digits.empty() || digits.size() > 2 || !std::ranges::all_of(digits, is_digit) ? std::string() : stem.substr(0, space);
}

std::string numbered(std::string stem, long number, const std::string &end) {
    const std::string rest = " " + std::to_string(number) + end;
    while (stem.size() + rest.size() > name_room && !stem.empty()) {
        // A whole letter at a time.
        while (stem.size() > 1 && (static_cast<unsigned char>(stem.back()) & 0xc0U) == 0x80U) stem.pop_back();
        stem.pop_back();
    }
    return stem + rest;
}

}

std::string free_name(const Fd &where, const std::string &name, bool whole) {
    if (!taken(where, name)) return name;
    auto [stem, end] = whole ? std::pair(name, std::string()) : split(name);
    if (end.size() > name_room / 2) stem = name, end.clear();
    // A number of ours, not one that belongs to the name.
    if (std::string base = uncounted(stem); !base.empty() && taken(where, base + end)) stem = std::move(base);
    for (long number = 2;; ++number)
        if (std::string next = numbered(stem, number, end); !taken(where, next)) return next;
}

Result<> rename_new(const Fd &from, const std::string &name, const Fd &where, const std::string &to, bool folder) {
    if (!::renameat2(from.get(), name.c_str(), where.get(), to.c_str(), RENAME_NOREPLACE)) { fasten(where, to); return {}; }
    if (errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) return why(errno);
    // This file system knows no such call (NFS, some of FUSE): an empty thing of ours holds the name until the real one takes it.
    Look ours;
    if (folder) {
        if (::mkdirat(where.get(), to.c_str(), 0700)) return why(errno);
    } else {
        const Fd held(open_raw(where.get(), to, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
        if (!held) return why(errno);
        if (const auto is = status(held.get())) ours = Look::of(*is);
    }
    if (!::renameat(from.get(), name.c_str(), where.get(), to.c_str())) return {};
    const int code = errno;
    if (folder) (void)::unlinkat(where.get(), to.c_str(), AT_REMOVEDIR);
    else if (const auto is = status_at(where.get(), to, false); is && Look::of(*is).same(ours)) (void)::unlinkat(where.get(), to.c_str(), 0);
    return why(code);
}

Result<std::string> settle(const Fd &from, const std::string &name, const Fd &where, const std::string &wanted, bool folder) {
    for (int tries = 0; tries < 1000; ++tries) {
        std::string to = free_name(where, wanted, folder);
        auto done = rename_new(from, name, where, to, folder);
        if (done) return to;
        if (done.error().code != EEXIST && done.error().code != ENOTEMPTY) return std::unexpected(std::move(done.error()));
    }
    return why(EEXIST);
}

// ---- what is ours and goes away again

namespace {

// Deletes what we made ourselves, also folders that say one may not. Never follows a link.
void drop(const Fd &where, const std::string &name, int depth = 0) {
    const auto is = status_at(where.get(), name, false);
    if (!is) return;
    if (!is_tree(*is)) { (void)::unlinkat(where.get(), name.c_str(), 0); return; }
    if (depth > deepest + 50) return;
    (void)!::fchmodat(where.get(), name.c_str(), 0700, 0);
    if (const Fd in(open_raw(where.get(), name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW)); in)
        for (const auto &one : entries(in, most).value_or(std::vector<Entry>())) drop(in, one.name, depth + 1);
    (void)::unlinkat(where.get(), name.c_str(), AT_REMOVEDIR);
}

}

std::string part_name() { return ".entropy-" + std::to_string(::getpid()) + ".part"; }

Part::~Part() {
    if (!there) return;
    try { drop(where, name); } catch (const std::exception &) { return; }      // the next copy into this folder clears it away
}

Result<std::string> Part::take_name(const std::string &wanted, bool folder) {
    auto got = settle(where, name, where, wanted, folder);
    if (got) there = false;
    return got;
}

void clear_leftovers(const Fd &where, long untouched) {
    const auto all = entries(where, most);
    if (!all) return;
    for (const auto &one : *all) {
        std::string_view digits = one.name;
        if (!digits.starts_with(".entropy-") || !digits.ends_with(".part")) continue;
        digits = digits.substr(9, digits.size() < 14 ? 0 : digits.size() - 14);
        const auto process = number<pid_t>(digits);
        if (!process || *process <= 0 || !std::ranges::all_of(digits, is_digit)) continue;
        if (*process != ::getpid() && exists("/proc/" + std::to_string(*process))) continue;
        const auto is = status_at(where.get(), one.name, false);
        if (!untouched || (is && ::time(nullptr) - std::max(is->st_mtim.tv_sec, is->st_ctim.tv_sec) > untouched)) drop(where, one.name);
    }
}

// ---- copying

namespace {

class Copier {
    std::vector<char> buffer{};
    bool by_hand = false;           // the kernel cannot copy between these two disks itself
    std::optional<Look> part{};     // the folder that is being made: a copy that comes past it would never end

    Result<std::size_t> piece(const Fd &in, const Fd &out, off_t at, std::size_t size) {
        while (!by_hand) {
            off64_t from = at, to = at;
            const ssize_t n = ::copy_file_range(in.get(), &from, out.get(), &to, size, 0);
            if (n > 0) return static_cast<std::size_t>(n);
            if (n == 0) break;      // the end, or a file of /proc that says it is empty: read() knows
            if (errno == EINTR) { if (stopped) return stop(); continue; }
            if (errno == ENOSPC || errno == EDQUOT || errno == EFBIG || errno == EIO) return why(errno);
            by_hand = true;
        }
        if (buffer.empty()) buffer.resize(1U << 20U);
        ssize_t n;
        do {
            if (stopped) return stop();
            n = ::pread(in.get(), buffer.data(), std::min(size, buffer.size()), at);
        } while (n < 0 && errno == EINTR);
        if (n < 0) return why(errno);
        std::string_view left(buffer.data(), static_cast<std::size_t>(n));
        while (!left.empty()) {
            const ssize_t put = ::pwrite(out.get(), left.data(), left.size(), at);
            if (put < 0 && errno == EINTR) { if (stopped) return stop(); continue; }
            if (put < 0) return why(errno);
            if (put == 0) return why(EIO);
            left.remove_prefix(static_cast<std::size_t>(put));
            at += put;
        }
        return static_cast<std::size_t>(n);
    }

    static bool as_before(const Fd &in, const Look &was) {
        const auto now = status(in.get());
        return now && was.same(Look::of(*now));
    }

    Result<> content(const Fd &in, const Fd &out, const struct stat &is) {
        if (stopped) return stop();
        if (!::ioctl(out.get(), FICLONE, in.get())) return {};      // all of it in one moment, and no room taken
        constexpr off_t step = 16 << 20, look = 64 << 20;
        const Look was = Look::of(is);
        const bool holes = is.st_blocks < is.st_size / 512;         // a disk image: what is empty stays so
        off_t at = 0, seen = 0;
        for (;;) {
            off_t end = std::numeric_limits<off_t>::max();
            if (holes) {
                const off_t data = ::lseek(in.get(), at, SEEK_DATA);
                if (data < 0 && errno == ENXIO) {                   // nothing but a hole is left
                    if (at < is.st_size && ::ftruncate(out.get(), is.st_size)) return why(errno);
                    break;
                }
                if (data >= at) {
                    at = data;
                    if (const off_t hole = ::lseek(in.get(), data, SEEK_HOLE); hole > data) end = hole;
                }
            }
            bool over = false;
            while (at < end) {
                if (stopped) return stop();
                const auto n = piece(in, out, at, static_cast<std::size_t>(std::min(step, end - at)));
                if (!n) return std::unexpected(n.error());
                if (*n == 0) { over = true; break; }
                at += static_cast<off_t>(*n);
                if (at - seen < look) continue;
                seen = at;
                if (!as_before(in, was)) return say("it changes while it is copied", changing);
            }
            if (over) break;
        }
        if (!as_before(in, was)) return say("it changes while it is copied", changing);
        return {};
    }

    // What a file has besides its content. A disk that has no room for such a thing goes without; one that is full says so.
    static Result<> dress(const Fd &in, const Fd &out, const struct stat &is) {
        const auto cannot = [](int code) { return code == ENOTSUP || code == EPERM || code == EACCES || code == ENODATA || code == EINVAL || code == ENOSYS; };
        std::string names(XATTR_LIST_MAX, '\0');
        const ssize_t length = ::flistxattr(in.get(), names.data(), names.size());
        if (length < 0 && !cannot(errno)) return why(errno);
        names.resize(length > 0 ? static_cast<std::size_t>(length) : 0);
        std::string value;
        for (std::string_view rest = names; !rest.empty();) {
            const std::string name(rest.substr(0, rest.find('\0')));
            rest.remove_prefix(std::min(rest.size(), name.size() + 1));
            value.resize(XATTR_SIZE_MAX);
            const ssize_t n = ::fgetxattr(in.get(), name.c_str(), value.data(), value.size());
            if (n >= 0 && !::fsetxattr(out.get(), name.c_str(), value.data(), static_cast<std::size_t>(n), 0)) continue;
            // ext4 has little room for them in each file, and says that the disk is full.
            if (n >= 0 && (errno == ENOSPC || errno == E2BIG || errno == ERANGE)) return say("its extended attributes do not fit there", errno);
            if (!cannot(errno)) return why(errno);
        }
        // Not the right to act as its owner: the copy is another's, ours.
        const mode_t mode = is.st_mode & (is.st_uid == ::geteuid() ? 07777U : 01777U);
        if (::fchmod(out.get(), mode) && !cannot(errno)) return why(errno);
        const std::array<timespec, 2> times{is.st_atim, is.st_mtim};
        if (::futimens(out.get(), times.data()) && !cannot(errno)) return why(errno);
        return {};
    }

    Result<Copied> file(const Fd &from, const std::string &name, const Fd &to, const std::string &as) {
        for (int tries = 3;;) {
            const Fd in(open_raw(from.get(), name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY));
            if (!in) return why(errno);
            const auto is = status(in.get());
            if (!is || !S_ISREG(is->st_mode)) return say("it is something else now");
            Fd out(open_raw(to.get(), as, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
            if (!out && errno == EEXIST) return say(as == name ? "this disk takes its name for another file's in the same folder" : in_the_way, EEXIST);
            if (!out) return why(errno);
            auto done = content(in, out, *is);
            if (done) done = dress(in, out, *is);
            const auto made = status(out.get());
            // A disk behind a network may say only now that it had no room.
            if (done && ::close(out.release()) && errno != EINTR) done = why(errno);
            if (done) return Copied{name, Look::of(*is), made ? made->st_size : is->st_size};
            if (done.error().code != changing || --tries == 0) return std::unexpected(std::move(done.error()));
            out.reset();
            if (::unlinkat(to.get(), as.c_str(), 0)) return why(errno);
            (void)::poll(nullptr, 0, 250);
        }
    }

    static Result<Copied> link(const Fd &from, const std::string &name, const Fd &to, const std::string &as, const struct stat &is) {
        std::string text(PATH_MAX, '\0');
        const ssize_t n = ::readlinkat(from.get(), name.c_str(), text.data(), text.size());
        if (n < 0) return why(errno);
        text.resize(static_cast<std::size_t>(n));
        if (::symlinkat(text.c_str(), to.get(), as.c_str())) return why(errno);
        const std::array<timespec, 2> times{is.st_atim, is.st_mtim};
        (void)::utimensat(to.get(), as.c_str(), times.data(), AT_SYMLINK_NOFOLLOW);
        return Copied{name, Look::of(is)};
    }

    Result<Copied> folder(const Fd &from, const std::string &name, const Fd &to, const std::string &as, int depth) {
        const auto mine = [&](Error error) { return std::unexpected(depth && error.code != was_stopped ? Error{name + ": " + error.text, error.code} : std::move(error)); };
        if (depth > deepest) return mine({"folders lie too deep in each other", 0});
        const Fd in(open_raw(from.get(), name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW));
        if (!in) return mine(why(errno).error());
        const auto is = status(in.get());
        if (!is) return mine(why(errno).error());
        if (part && part->is(Look::of(*is))) return mine({"a folder does not fit into itself", 0});
        if (::mkdirat(to.get(), as.c_str(), 0700))
            return mine(errno == EEXIST ? Error{as == name ? "this disk takes its name for another folder's in the same place" : in_the_way, EEXIST} : why(errno).error());
        const Fd out(open_raw(to.get(), as, O_RDONLY | O_DIRECTORY | O_NOFOLLOW));
        if (!out) return mine(why(errno).error());
        if (!part) if (const auto made = status(out.get())) part = Look::of(*made);
        const auto all = entries(in, most);
        if (!all) return mine(all.error().code == EFBIG ? all.error() : why(all.error().code).error());
        Copied copied{name, Look::of(*is)};
        copied.inside.reserve(all->size());
        for (const auto &one : *all) {
            auto done = thing(in, one.name, out, one.name, depth + 1);
            if (!done) return done;
            copied.inside.push_back(std::move(*done));
        }
        if (auto done = dress(in, out, *is); !done) return mine(std::move(done.error()));
        return copied;
    }
public:
    Result<Copied> thing(const Fd &from, const std::string &name, const Fd &to, const std::string &as, int depth = 0) {
        if (stopped) return stop();
        const auto is = status_at(from.get(), name, false);
        Result<Copied> done = std::unexpected(Error{});
        if (!is) done = why(errno);
        else if (is_tree(*is)) return folder(from, name, to, as, depth);        // it says itself what it is about
        else if (S_ISREG(is->st_mode)) done = file(from, name, to, as);
        else if (S_ISLNK(is->st_mode)) done = link(from, name, to, as, *is);
        else done = say("a pipe, a socket or a device cannot be copied");
        if (!done && depth && done.error().code != was_stopped) done.error().text.insert(0, name + ": ");
        return done;
    }
};

}

Result<Copied> copy(const Fd &from, const std::string &name, const Fd &to, const std::string &as) { return Copier().thing(from, name, to, as); }

namespace {
// Not every file system has such a call. Any other error, also one nobody thought of, may mean that something is not there: a disk that was
// pulled out says EIO, ENODEV or, on btrfs, EROFS, and one behind a network ESTALE.
Result<> kept(int (*call)(int), const Fd &what) {
    for (int tries = 100; call(what.get());) {
        if (errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP) break;
        if (errno != EINTR || --tries == 0) return why(errno);
    }
    return {};
}
}

Result<> all_on_disk(const Fd &where) { return kept(::syncfs, where); }
Result<> folder_on_disk(const Fd &where) { return kept(::fsync, where); }
Result<> name_on_disk(const Fd &where, const std::string &name) {
    const Fd one(open_raw(where.get(), name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY));
    if (auto done = one ? kept(::fsync, one) : all_on_disk(where); !done) return done;
    return folder_on_disk(where);
}

void fasten(const Fd &where, const std::string &name) {
    struct statfs disk{};
    if (!::fstatfs(where.get(), &disk) && disk.f_type == MSDOS_SUPER_MAGIC) (void)name_on_disk(where, name);
}

Result<> on_disk(const Fd &where, const std::string &name) {
    const auto is = status_at(where.get(), name, false);
    if (!is) return why(errno);
    if (S_ISREG(is->st_mode)) {
        const Fd one(open_raw(where.get(), name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK));
        // A file that nobody may read: then all of the disk.
        if (one) return kept(::fsync, one);
    }
    return all_on_disk(where);
}

// ---- and deleting what was copied

namespace {

std::unexpected<Error> has_changed() { return say("it is copied, but the old one has changed since and stays", changing); }
std::unexpected<Error> may_not() { return say("it is copied, but the old one cannot be deleted"); }

// May what is in this folder be deleted? In one like /tmp only by the owner of either.
bool open_to_us(const Fd &folder) { return !::faccessat(folder.get(), ".", W_OK | X_OK, AT_EACCESS); }
bool guarded(const struct stat &folder, const struct stat &one) {
    const uid_t us = ::geteuid();
    return us && folder.st_mode & S_ISVTX && folder.st_uid != us && one.st_uid != us;
}

// All of it is looked at before the first thing goes, so that half a folder is never the answer.
Result<> all_there(const Fd &from, const struct stat &folder, const Copied &what) {
    const auto now = status_at(from.get(), what.name, false);
    if (!now && errno != ENOENT) return may_not();
    if (!now || !what.was.same(Look::of(*now))) return has_changed();
    if (guarded(folder, *now)) return may_not();
    if (!is_tree(*now)) return {};
    const Fd in(open_raw(from.get(), what.name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW));
    if (!in) return may_not();
    const auto is = status(in.get());
    const auto names = entries(in, most);
    if (!is || !names) return may_not();
    if (names->size() != what.inside.size() || !what.was.same(Look::of(*is))) return has_changed();
    if (!open_to_us(in)) return may_not();
    for (const auto &one : what.inside)
        if (auto good = all_there(in, *is, one); !good) return good;
    return {};
}

Result<> wipe(const Fd &from, const Copied &what) {
    const auto now = status_at(from.get(), what.name, false);
    if (!now) return errno == ENOENT ? Result<>() : may_not();
    if (S_ISDIR(what.was.kind)) {
        const Fd in(open_raw(from.get(), what.name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW));
        if (!in) return errno == ENOTDIR || errno == ELOOP ? has_changed() : may_not();
        for (const auto &one : what.inside)
            if (auto done = wipe(in, one); !done) return done;
        // Something new in it keeps the folder.
        if (::unlinkat(from.get(), what.name.c_str(), AT_REMOVEDIR)) return errno == ENOTEMPTY || errno == EEXIST ? has_changed() : may_not();
        return {};
    }
    if (!what.was.same(Look::of(*now))) return has_changed();
    if (::unlinkat(from.get(), what.name.c_str(), 0)) return may_not();
    return {};
}

}

Result<> arrived(const Fd &where, const std::string &name, const Copied &what) {
    const auto is = status_at(where.get(), name, false);
    if (!is || (is->st_mode & S_IFMT) != what.was.kind || (S_ISREG(is->st_mode) && is->st_size != what.size)) return say("the copy is not whole any more, so the old one stays", changing);
    if (!is_tree(*is)) return {};
    const Fd in(open_raw(where.get(), name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW));
    if (!in) return errno == EACCES ? Result<>() : why(errno);      // its mode came along
    for (const auto &one : what.inside)
        if (auto good = arrived(in, one.name, one); !good) return good;
    return {};
}

Result<> delete_copied(const Fd &from, const Copied &what) {
    const auto folder = status(from.get());
    if (!folder) return may_not();
    if (!status_at(from.get(), what.name, false) && errno == ENOENT) return {};      // somebody was quicker
    if (!open_to_us(from)) return may_not();
    if (auto good = all_there(from, *folder, what); !good) return good;
    return wipe(from, what);
}

}
