// Author: etonedemid
// Where things are. The folders keep their names: menus, keys, hooks and other programs read them too.
#pragma once
#include <cstring>
#include <entropy/files.hpp>

namespace theme {

inline const std::string &home() {
    static const std::string path = entropy::environment("HOME");
    return path;
}
inline std::string in_home(std::string_view path) { return (home() + "/").append(path); }
inline std::string xdg(const char *name, std::string_view otherwise) {
    std::string path = entropy::environment(name);
    return path.starts_with('/') ? path : in_home(otherwise);
}
inline std::string desktop_folder() {
    std::string path = entropy::environment("ENTROPY_PATH");
    return path.empty() ? "/usr/share/entropy/desktop" : path;
}
inline std::string current(std::string_view name) { return in_home(".local/state/entropy/current/").append(name); }
inline std::string runtime(std::string_view name) {
    std::string folder = entropy::environment("XDG_RUNTIME_DIR");
    return ((folder.empty() ? "/tmp" : folder) + "/").append(name);
}
inline std::string entropy_state(std::string_view name) { return in_home(".local/state/entropy/").append(name); }

// Themes and icon sets come from strangers' repositories, where a megabyte of zeros costs nothing. What is read of them is some
// kilobytes; this is far above any.
inline constexpr std::size_t text_limit = 1U << 20U;

// The order in which the shell's globs, sort and the pickers show names: the language's, and by bytes where that sees no difference.
inline bool before(const std::string &a, const std::string &b) {
    int order = std::strcoll(a.c_str(), b.c_str());
    return order ? order < 0 : a < b;
}

// A note for whoever reads the errors: the terminal, or the log of a change that runs behind.
inline void note(std::string_view text) {
    (void)entropy::write_all(2, std::string(text) + "\n", "a note");
}
inline void note(const entropy::Error &error) { note("entropy-theme: " + error.text); }

}
