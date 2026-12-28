// Author: etonedemid
// Launchers: desktop entries that start a program or open an address.
#pragma once
#include "g.hpp"
#include <entropy/error.hpp>
#include <optional>
#include <string>

namespace desk {

inline constexpr std::size_t largest_launcher = 1U << 20U;      // as much as is read of one

class Launcher {
    Own<GKeyFile> keys;
    explicit Launcher(Own<GKeyFile> from) : keys(std::move(from)) {}
public:
    // Nothing where PATH is none, or one that cannot be read.
    static std::optional<Launcher> of(const std::string &path);
    static std::optional<Launcher> read(std::string text);
    [[nodiscard]] std::string word(const char *key) const;
    [[nodiscard]] std::string local_word(const char *key) const;      // in the owner's language
    // Where one of Type=Link leads.
    [[nodiscard]] std::string address() const;
    // What one sees of a launcher is the name inside it. The whole file with that changed.
    [[nodiscard]] std::string renamed(const std::string &name) const;
};

// A launcher runs a command, and a download can be one. It counts as a launcher once it may be run, or is the system's. On a USB
// stick every file may be run, so a link to one there says nothing. An error where the file is gone.
entropy::Result<bool> trusted(const std::string &path);
// Is this where launchers live? One from anywhere else has to be allowed first.
bool ours(const std::string &path);

}
