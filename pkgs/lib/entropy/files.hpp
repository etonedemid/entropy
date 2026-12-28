// Author: etonedemid
// Files. Reads have a limit and refuse what is no plain file; a pipe or device somebody put there never holds a program up.
// Writes go beside the file and take its name when they are whole, so that nobody ever reads half of one.
#pragma once
#include "error.hpp"
#include "owned.hpp"
#include "text.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <linux/fs.h>
#include <memory>
#include <poll.h>
#include <span>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <vector>

namespace entropy {

inline constexpr std::size_t usual_limit = 16U << 20U;

// -- the calls into C that take varargs or raw structures, in one place each
inline int open_raw(int folder, const std::string &name, int flags, mode_t mode = 0666) {
    int fd;
    do fd = ::openat(folder, name.c_str(), flags | O_CLOEXEC, mode); while (fd < 0 && errno == EINTR);
    return fd;
}
inline std::optional<struct stat> status(int fd) {
    struct stat found{};
    if (::fstat(fd, &found)) return std::nullopt;
    return found;
}
inline std::optional<struct stat> status_at(int folder, const std::string &name, bool follow = true) {
    struct stat found{};
    if (::fstatat(folder, name.c_str(), &found, follow ? 0 : AT_SYMLINK_NOFOLLOW)) return std::nullopt;
    return found;
}
inline std::optional<struct stat> status(const std::string &path, bool follow = true) { return status_at(AT_FDCWD, path, follow); }
inline bool is_file(const std::string &path) { auto s = status(path); return s && S_ISREG(s->st_mode); }
inline bool is_folder(const std::string &path) { auto s = status(path); return s && S_ISDIR(s->st_mode); }
inline bool is_link(const std::string &path) { auto s = status(path, false); return s && S_ISLNK(s->st_mode); }
inline bool exists(const std::string &path) { return status(path).has_value(); }

template <Passing T> void base_name(T &&) = delete;
template <Passing T> void folder_of(T &&) = delete;
inline std::string_view base_name(std::string_view path) { return path.substr(path.rfind('/') + 1); }
inline std::string_view folder_of(std::string_view path) {
    std::size_t at = path.rfind('/');
    return at == std::string_view::npos ? std::string_view(".") : at == 0 ? path.substr(0, 1) : path.substr(0, at);
}

// The text of a symbolic link, and where a path ends once every link in it is followed. "" when there is none.
inline std::string link_text(const std::string &path) {
    std::error_code error;
    auto to = std::filesystem::read_symlink(path, error);
    return error ? std::string() : to.string();
}
inline std::string real_path(const std::string &path) {
    std::error_code error;
    auto to = std::filesystem::weakly_canonical(path, error);
    return error ? std::string() : to.string();
}

inline Result<Fd> open_folder(const std::string &path, int within = AT_FDCWD, bool follow = true) {
    Fd fd(open_raw(within, path, O_RDONLY | O_DIRECTORY | (follow ? 0 : O_NOFOLLOW)));
    if (!fd) return failed(errno, "cannot open the folder", path);
    return fd;
}
inline Result<Fd> open_file(const std::string &path, int within = AT_FDCWD, bool follow = true) {
    Fd fd(open_raw(within, path, O_RDONLY | O_NONBLOCK | (follow ? 0 : O_NOFOLLOW)));
    if (!fd) return failed(errno, "cannot open", path);
    auto what = status(fd.get());
    if (!what || !S_ISREG(what->st_mode)) return fail(path + " is not a plain file");
    return fd;
}

inline Result<std::string> read_all(const Fd &from, std::size_t limit, std::string_view name) {
    std::string out;
    auto size = status(from.get());
    // One byte more than the file says it has: the read that finds the end needs no second round.
    out.resize(size && size->st_size > 0 ? std::min(static_cast<std::size_t>(size->st_size), limit) + 1 : 4096);
    for (std::size_t have = 0;;) {
        auto room = std::span(out).subspan(have);
        ssize_t n = ::read(from.get(), room.data(), room.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return failed(errno, "cannot read", name);
        have += static_cast<std::size_t>(n);
        if (n == 0) { out.resize(have); return out; }
        if (have > limit) return too_large(std::string(name) + " is larger than it may be");
        if (have == out.size()) out.resize(std::min(out.size() * 2, limit + 1));
    }
}
inline Result<std::string> read_file(const std::string &path, std::size_t limit = usual_limit, int within = AT_FDCWD, bool follow = true) {
    auto fd = open_file(path, within, follow);
    if (!fd) return std::unexpected(std::move(fd.error()));
    return read_all(*fd, limit, path);
}
// For files that may well not be there.
inline std::string text_of(const std::string &path, std::size_t limit = usual_limit) { return read_file(path, limit).value_or(std::string()); }

// After a write that failed: may it be tried again? A pipe or terminal whose owner set it not to wait is waited for here.
inline bool try_again(int to) {
    if (errno != EAGAIN) return errno == EINTR;
    auto what = status(to);
    if (!what || S_ISREG(what->st_mode)) return false;      // /sys says EAGAIN too, and has nothing to wait for
    pollfd ends{to, POLLOUT, 0};
    return ::poll(&ends, 1, -1) > 0 || errno == EINTR;
}
inline Result<> write_all(int to, std::string_view text, std::string_view name) {
    while (!text.empty()) {
        ssize_t n = ::write(to, text.data(), text.size());
        if (n < 0 && try_again(to)) continue;
        if (n < 0) return failed(errno, "cannot write", name);
        text.remove_prefix(static_cast<std::size_t>(n));
    }
    return {};
}
inline Result<> write_all(const Fd &to, std::string_view text, std::string_view name) { return write_all(to.get(), text, name); }

// A new file that is still nobody's. Leaves nothing behind when it is not given its name.
class Beside {
    std::string target, path;
    Fd fd;
public:
    // MODE from the start: who opens a private file while it is written reads all of it.
    static Result<Beside> of(const std::string &target, mode_t mode = 0666) {
        Beside b;
        b.target = target;
        for (int i = 0; i < 100; ++i) {
            b.path = std::string(folder_of(target)) + "/." + std::string(base_name(target)) + ".new-" + std::to_string(::getpid()) + "-" + std::to_string(i);
            b.fd = Fd(open_raw(AT_FDCWD, b.path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, mode));
            if (b.fd) return b;
            if (errno != EEXIST) break;
        }
        int code = errno;
        b.path.clear();
        return failed(code, "cannot write beside", target);
    }
    Beside(Beside &&from) noexcept : target(std::move(from.target)), path(std::exchange(from.path, {})), fd(std::move(from.fd)) {}
    Beside &operator=(Beside &&) = delete;
    Beside(const Beside &) = delete;
    Beside &operator=(const Beside &) = delete;
    ~Beside() { if (!path.empty()) ::unlink(path.c_str()); }
    [[nodiscard]] const Fd &file() const { return fd; }
    Result<> keep() {
        if (::rename(path.c_str(), target.c_str())) return failed(errno, "cannot replace", target);
        path.clear();
        return {};
    }
private:
    Beside() = default;
};

// For a folder nobody reads yet: straight in, and an error when there is something of that name.
inline Result<> create_file(const std::string &path, std::string_view text) {
    Fd fd(open_raw(AT_FDCWD, path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW));
    if (!fd) return failed(errno, "cannot create", path);
    return write_all(fd, text, path);
}
// The new file has the mode of the one it replaces.
inline Result<> write_file(const std::string &path, std::string_view text) {
    auto old = status(path, false);
    if (old && !S_ISREG(old->st_mode)) old.reset();
    auto beside = Beside::of(path, old ? old->st_mode & 0777U : 0666U);
    if (!beside) return std::unexpected(std::move(beside.error()));
    if (old && ::fchmod(beside->file().get(), old->st_mode & 07777U)) return failed(errno, "cannot set the mode of", path);
    if (auto done = write_all(beside->file(), text, path); !done) return done;
    return beside->keep();
}
// True when it was written, false when the file said that already: a program that watches it is not woken for nothing.
inline Result<bool> write_if_new(const std::string &path, std::string_view text) {
    if (auto old = read_file(path, text.size() + 1, AT_FDCWD, false); old && *old == text) return false;
    if (auto done = write_file(path, text); !done) return std::unexpected(std::move(done.error()));
    return true;
}

inline Result<> make_folders(const std::string &path) {
    if (is_folder(path)) return {};
    std::error_code error;
    std::filesystem::create_directories(path, error);
    if (error && !is_folder(path)) return failed(error.value(), "cannot make the folder", path);
    return {};
}
// Never follows a link out of PATH.
inline Result<> remove_tree(const std::string &path) {
    std::error_code error;
    std::filesystem::remove_all(path, error);
    if (error) return failed(error.value(), "cannot delete", path);
    return {};
}
// PATH points at TO from one moment to the next, as `ln -nsf` nearly does.
inline Result<> point(const std::string &path, const std::string &to) {
    if (is_link(path) && link_text(path) == to) return {};
    std::string beside = path + ".new-" + std::to_string(::getpid());
    ::unlink(beside.c_str());
    if (::symlink(to.c_str(), beside.c_str())) return failed(errno, "cannot make a link beside", path);
    if (::rename(beside.c_str(), path.c_str())) {
        int code = errno;
        ::unlink(beside.c_str());
        return failed(code, "cannot replace", path);
    }
    return {};
}
// A and B change places: at every moment each of the two names has something whole. Where the file system cannot, B goes first.
inline Result<> swap_names(const std::string &a, const std::string &b) {
    if (!::renameat2(AT_FDCWD, a.c_str(), AT_FDCWD, b.c_str(), RENAME_EXCHANGE)) return {};
    if (errno != ENOENT && errno != EINVAL && errno != ENOSYS) return failed(errno, "cannot exchange", b);
    if (auto gone = remove_tree(b); !gone) return gone;
    if (::rename(a.c_str(), b.c_str())) return failed(errno, "cannot rename to", b);
    return {};
}

// What is in a folder, by name. TYPE is DT_REG, DT_DIR, DT_LNK or something nobody here wants.
struct Entry {
    std::string name;
    unsigned char type;
};
inline Result<std::vector<Entry>> entries(const Fd &folder, std::size_t limit = 100000) {
    struct Close { void operator()(DIR *d) const { ::closedir(d); } };
    // readdir() takes the descriptor for itself, and a second one of the same folder shares its place in it: a new one.
    Fd own(open_raw(folder.get(), ".", O_RDONLY | O_DIRECTORY));
    if (!own) return failed(errno, "cannot open a folder again");
    std::unique_ptr<DIR, Close> dir(::fdopendir(own.get()));
    if (!dir) return failed(errno, "cannot list a folder");
    (void)own.release();
    std::vector<Entry> out;
    for (errno = 0; const dirent *found = ::readdir(dir.get()); errno = 0) {
        std::string_view name(static_cast<const char *>(found->d_name));
        if (name == "." || name == "..") continue;
        if (out.size() == limit) return too_large("a folder holds more than " + std::to_string(limit) + " files");
        unsigned char type = found->d_type;
        if (type == DT_UNKNOWN)
            if (auto s = status_at(::dirfd(dir.get()), std::string(name), false)) type = S_ISREG(s->st_mode) ? DT_REG : S_ISDIR(s->st_mode) ? DT_DIR : S_ISLNK(s->st_mode) ? DT_LNK : DT_UNKNOWN;
        out.push_back({std::string(name), type});
    }
    if (errno) return failed(errno, "cannot list a folder");
    return out;
}
inline std::vector<Entry> entries(const std::string &path, std::size_t limit = 100000) {
    auto folder = open_folder(path);
    if (!folder) return {};
    return entries(*folder, limit).value_or(std::vector<Entry>());
}

// FROM's bytes into TO: the same blocks where the file system shares them, copied inside the kernel where it can.
inline Result<> copy_bytes(const Fd &from, const Fd &to, std::uint64_t limit, std::string_view name) {
    auto size = status(from.get());
    if (!size) return failed(errno, "cannot look at", name);
    if (size->st_size < 0 || static_cast<std::uint64_t>(size->st_size) > limit) return too_large(std::string(name) + " is larger than it may be");
    if (!::ioctl(to.get(), FICLONE, from.get())) return {};
    std::uint64_t have = 0;
    for (;;) {
        ssize_t n = ::copy_file_range(from.get(), nullptr, to.get(), nullptr, 1U << 30U, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && have == 0) break;   // this pair of file systems cannot: by hand
        if (n < 0) return failed(errno, "cannot copy", name);
        if (n == 0 && have > 0) return {};
        if (n == 0) break;               // /proc and the like say 0 bytes where there are some
        if ((have += static_cast<std::uint64_t>(n)) > limit) return too_large(std::string(name) + " is larger than it may be");
    }
    std::vector<char> buffer(1U << 18U);
    for (;;) {
        ssize_t n = ::read(from.get(), buffer.data(), buffer.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return failed(errno, "cannot read", name);
        if (n == 0) return {};
        if ((have += static_cast<std::uint64_t>(n)) > limit) return too_large(std::string(name) + " is larger than it may be");
        if (auto done = write_all(to, {buffer.data(), static_cast<std::size_t>(n)}, name); !done) return done;
    }
}

}
