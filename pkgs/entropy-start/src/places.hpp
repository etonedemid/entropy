// Author: etonedemid
// Where things are, and how we print. Menus, hooks and other programs read the same folders.
#pragma once
#include <clocale>
#include <cstring>
#include <entropy/files.hpp>

namespace start {

inline const std::string &home() {
    static const std::string path = entropy::environment("HOME");
    return path;
}
inline std::string in_home(std::string_view path) { return (home() + "/").append(path); }
inline std::string or_else(const char *name, std::string_view otherwise) {
    std::string value = entropy::environment(name, 1U << 16U);
    return value.empty() ? std::string(otherwise) : value;
}
inline std::string desktop_folder() { return or_else("ENTROPY_PATH", "/usr/share/entropy/desktop"); }      // ssh does not say it
inline std::string state(std::string_view name) { return in_home(".local/state/entropy/").append(name); }
// Where the session keeps its sockets, and where the scripts keep locks: they differ in what they take when nobody says.
inline std::string session_folder() { return or_else("XDG_RUNTIME_DIR", "/run/user/" + std::to_string(::getuid())); }
inline std::string lock_folder() { return or_else("XDG_RUNTIME_DIR", "/tmp"); }

// Settings, answers and lists of other programs are some kilobytes; this is far above any.
inline constexpr std::size_t text_limit = 4U << 20U;

inline void note(std::string_view text) { (void)entropy::write_all(2, std::string(text) + "\n", "a note"); }

inline bool heard = true;       // everything we printed found its way out
inline void print(std::string_view text) { heard = entropy::write_all(1, text, "the answer").has_value() && heard; }
inline void print_line(std::string text) { print(text += '\n'); }

// The order in which the scripts' globs gave names: the language's, and by bytes where that sees no difference.
inline void sort_names(std::vector<std::string> &names) {
    static const bool ready = std::setlocale(LC_COLLATE, "") != nullptr;
    (void)ready;
    std::ranges::sort(names, [](const std::string &a, const std::string &b) {
        int order = std::strcoll(a.c_str(), b.c_str());
        return order ? order < 0 : a < b;
    });
}
inline std::vector<std::string> names_in(const std::string &folder) {
    std::vector<std::string> names;
    for (auto &entry : entropy::entries(folder))
        if (!entry.name.starts_with('.')) names.push_back(std::move(entry.name));
    sort_names(names);
    return names;
}

// "a:b" as `IFS=: read -ra` takes it apart: empty ones stay, one behind the last colon does not count.
inline std::vector<std::string> split(std::string_view text, char at) {
    std::vector<std::string> out;
    while (!text.empty()) {
        std::size_t end = std::min(text.find(at), text.size());
        out.emplace_back(text.substr(0, end));
        text.remove_prefix(std::min(text.size(), end + 1));
    }
    return out;
}

inline bool all_digits(std::string_view text) { return !text.empty() && std::ranges::all_of(text, entropy::is_digit); }

}
