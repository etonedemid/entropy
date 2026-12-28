// Author: etonedemid
// Errors are values: a function that can fail returns Result, and the error is one sentence for a person.
#pragma once
#include <cerrno>
#include <cstdlib>
#include <expected>
#include <string>
#include <string_view>
#include <system_error>

namespace entropy {

struct Error {
    std::string text;
    int code = 0;   // errno, where there was one
};
template <class T = void> using Result = std::expected<T, Error>;

inline std::unexpected<Error> fail(std::string text) { return std::unexpected(Error{std::move(text), 0}); }

// "cannot open /x: No such file or directory". CODE is taken before WHAT is put together, which may change errno.
inline std::unexpected<Error> failed(int code, std::string_view what, std::string_view name = {}) {
    std::string text(what);
    if (!name.empty()) (text += ' ') += name;
    return std::unexpected(Error{(text += ": ") += std::generic_category().message(code), code});
}

// EFBIG, whoever noticed: the kernel or a limit of ours.
inline std::unexpected<Error> too_large(std::string text) { return std::unexpected(Error{std::move(text), EFBIG}); }

// Is it about this one file? A full or broken disk and a limit are about all that would follow.
inline bool one_file(int code) { return code != EFBIG && code != ENOSPC && code != EDQUOT && code != EIO && code != EROFS; }

// An environment variable, "" when it is not there. The environment comes from outside: nothing in it is longer than this.
inline std::string environment(const char *name, std::size_t limit = 4096) {
    const char *found = std::getenv(name);
    if (!found) return {};
    std::string_view value(found);
    return value.size() > limit ? std::string() : std::string(value);
}

}
