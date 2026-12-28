// Author: etonedemid
// Names inside a folder, reached through no link: a folder that turns into one while we work leads nowhere, instead of out.
#pragma once
#include "names.hpp"
#include <entropy/files.hpp>
#include <linux/openat2.h>
#include <map>
#include <set>
#include <sys/syscall.h>
#include <sys/xattr.h>

namespace command {

// A number of errno, 0 when all went well.
using Errno = int;
template <class T> using Got = std::expected<T, Errno>;

inline Got<Fd> open_inside(int folder, const std::string &name, int flags) {
    open_how how{};
    how.flags = static_cast<std::uint64_t>(flags | O_CLOEXEC);
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS;
    for (int again = 0;; ++again) {
        const long fd = ::syscall(SYS_openat2, folder, name.c_str(), &how, sizeof how);
        if (fd >= 0) return Fd(static_cast<int>(fd));
        // EAGAIN: something was renamed on the way at that moment, and the kernel cannot tell where it ended.
        if (errno != EINTR && (errno != EAGAIN || again > 1000)) return std::unexpected(errno);
    }
}

// The folder at a full path, when no link leads to it.
inline Got<Fd> open_folder(const std::string &path) {
    const Fd top(open_raw(AT_FDCWD, "/", O_PATH | O_DIRECTORY));
    if (!top) return std::unexpected(errno);
    return open_inside(top.get(), path == "/" ? "." : path.substr(1), O_PATH | O_DIRECTORY);
}

// What is there, the link itself for a link. Nothing there is nothing; anything else that stops us is an error.
inline Got<std::optional<struct stat>> look(int folder, const std::string &name) {
    struct stat found{};
    if (!::fstatat(folder, name.c_str(), &found, AT_SYMLINK_NOFOLLOW)) return found;
    if (errno == ENOENT || errno == ENOTDIR || errno == ELOOP) return std::nullopt;
    return std::unexpected(errno);
}
inline Got<std::optional<struct stat>> look(const std::string &path) { return look(AT_FDCWD, path); }
// The same, with whatever stops us as nothing: os.path.lexists.
inline bool is_there(const std::string &path) { return look(path).value_or(std::nullopt).has_value(); }

inline bool same_time(const timespec &a, const timespec &b) { return a.tv_sec == b.tv_sec && a.tv_nsec == b.tv_nsec; }
// Its number and change time: no program can set the second, so nothing at all happened to it.
inline bool is_untouched(const struct stat &a, const struct stat &b) { return a.st_ino == b.st_ino && same_time(a.st_ctim, b.st_ctim); }

// The names in a folder that was just opened to be read, in no order. Once: a second look would begin where this one ended.
inline Got<std::vector<std::string>> names_in(const Fd &folder) {
    struct Close { void operator()(DIR *d) const { ::closedir(d); } };
    // Opening "." anew would ask for more: a folder that may be read and not entered still has its names.
    Fd own(::fcntl(folder.get(), F_DUPFD_CLOEXEC, 3));
    if (!own) return std::unexpected(errno);
    std::unique_ptr<DIR, Close> dir(::fdopendir(own.get()));
    if (!dir) return std::unexpected(errno);
    (void)own.release();
    std::vector<std::string> out;
    for (errno = 0; const dirent *found = ::readdir(dir.get()); errno = 0) {
        const std::string_view name(static_cast<const char *>(found->d_name));
        if (name != "." && name != "..") out.emplace_back(name);
        if (out.size() > 20'000'000) return std::unexpected(EFBIG);
    }
    if (errno) return std::unexpected(errno);
    return out;
}

// A second name for what a descriptor holds, whatever it was opened for: calls that take only a path get this one, and it cannot
// lead anywhere else.
inline std::string by_number(const Fd &fd) { return "/proc/self/fd/" + std::to_string(fd.get()); }

using Attributes = std::map<std::string, std::string, std::less<>>;
// The extended attributes of a file or folder; none when they cannot be read.
inline Attributes attributes_of(const std::string &handle) {
    if (::listxattr(handle.c_str(), nullptr, 0) <= 0) return {};        // nearly always
    std::string list(1U << 16U, '\0');          // the kernel's own limits, for the names and for each value
    const ssize_t size = ::listxattr(handle.c_str(), list.data(), list.size());
    if (size <= 0) return {};
    list.resize(static_cast<std::size_t>(size));
    Attributes out;
    std::string value(1U << 16U, '\0');
    for (std::string_view rest = list; !rest.empty();) {
        const std::string name(rest.substr(0, rest.find('\0')));
        rest.remove_prefix(std::min(rest.size(), name.size() + 1));
        const ssize_t n = ::getxattr(handle.c_str(), name.c_str(), value.data(), value.size());
        if (n < 0) return {};
        out.emplace(name, value.substr(0, static_cast<std::size_t>(n)));
    }
    return out;
}

inline Got<std::string> text_of_link(int folder, const std::string &name) {
    std::string text(PATH_MAX, '\0');
    const ssize_t n = ::readlinkat(folder, name.c_str(), text.data(), text.size());
    if (n < 0) return std::unexpected(errno);
    text.resize(static_cast<std::size_t>(n));
    return text;
}

// Every place something is mounted on, inside FOLDER and as seen from there, "" for FOLDER itself. A bind mount of the same disk looks like any other folder.
inline std::set<std::string, std::less<>> mounts_in(std::string_view text, std::string_view folder) {
    std::set<std::string, std::less<>> out;
    for (std::string_view line : lines(text)) {
        std::string_view field = line;
        for (int i = 0; i < 4 && !field.empty(); ++i) field.remove_prefix(std::min(field.size(), field.find(' ') == field.npos ? field.size() : field.find(' ') + 1));
        field = field.substr(0, field.find(' '));
        std::string path;
        while (!field.empty()) {
            auto octal = [&](std::size_t at) { return field.size() > at && field[at] >= '0' && field[at] <= '7'; };
            if (field[0] == '\\' && octal(1) && octal(2) && octal(3)) {
                path += static_cast<char>((field[1] - '0') * 64 + (field[2] - '0') * 8 + (field[3] - '0'));
                field.remove_prefix(4);
            } else {
                path += field.front();
                field.remove_prefix(1);
            }
        }
        if (path == folder) out.emplace();
        else if (is_under(path, folder)) out.emplace(seen_from(path, folder));
    }
    return out;
}
inline std::set<std::string, std::less<>> mounts_in(std::string_view folder) { return mounts_in(text_of("/proc/self/mountinfo"), folder); }

}
