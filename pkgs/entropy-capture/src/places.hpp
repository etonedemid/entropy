// Author: etonedemid
// Where things are, how we print, and how we hand over to other programs. The scripts that do what is rare lie in /usr/lib/entropy/capture.
#pragma once
#include <csignal>
#include <entropy/files.hpp>
#include <entropy/run.hpp>

namespace capture {

using Texts = std::span<const std::string>;

inline const std::string &home() {
    static const std::string path = entropy::environment("HOME");
    return path;
}
inline std::string or_else(const char *name, std::string_view otherwise) {
    std::string value = entropy::environment(name, 1U << 16U);
    return value.empty() ? std::string(otherwise) : value;
}
// The same place for others, who work in another folder.
inline std::string from_root(std::string path) {
    std::error_code error;
    return path.starts_with('/') ? path : (std::filesystem::current_path(error) / path).string();
}
// Where we lie. An update may have put a new one there while we run.
inline std::string self() {
    std::string path = entropy::link_text("/proc/self/exe");
    constexpr std::string_view gone = " (deleted)";
    if (path.ends_with(gone)) path.resize(path.size() - gone.size());
    return entropy::is_file(path) ? path : "/usr/bin/entropy-capture";
}
// Private to this user, and gone with the session.
inline std::string session_folder() { return or_else("XDG_RUNTIME_DIR", "/run/user/" + std::to_string(::getuid())); }

inline void note(std::string_view text) { (void)entropy::write_all(2, "entropy-capture: " + std::string(text) + "\n", "a note"); }
inline bool printed = true;     // everything we printed found its way out
inline void print_line(std::string text) { printed = entropy::write_all(1, text += '\n', "the answer").has_value() && printed; }

// XDG_PICTURES_DIR and the like: a file that shells read, with lines as XDG_VIDEOS_DIR="$HOME/Videos".
inline std::string user_folder(std::string_view name, std::string_view otherwise) {
    std::string found = entropy::environment(std::string(name).c_str());
    const std::string file = entropy::text_of(home() + "/.config/user-dirs.dirs", 1U << 16U);
    for (auto line : entropy::lines(file)) {
        line = entropy::trim(line);
        if (line.starts_with("export ")) line = entropy::trim(line.substr(7));
        if (!line.starts_with(name) || !line.substr(name.size()).starts_with('=')) continue;
        line.remove_prefix(name.size() + 1);
        const std::string_view ends = line.starts_with('"') ? "\"" : " \t;";
        if (line.starts_with('"')) line.remove_prefix(1);
        std::string value;
        if (line.starts_with("$HOME")) value = home(), line.remove_prefix(5);
        else if (line.starts_with("${HOME}")) value = home(), line.remove_prefix(7);
        bool plain = true;              // more than a path is a matter for shells
        for (std::size_t i = 0; i < line.size() && !ends.contains(line[i]); ++i) {
            plain = plain && line[i] != '$' && line[i] != '`';
            value += line[i] == '\\' && i + 1 < line.size() ? line[++i] : line[i];
        }
        if (plain) found = std::move(value);
    }
    return found.empty() ? home() + "/" + std::string(otherwise) : found;
}

inline std::vector<std::string> with(std::vector<std::string> front, Texts rest) {
    front.insert(front.end(), rest.begin(), rest.end());
    return front;
}
// We are this program from here on. Comes back only when it cannot be started, with the code a shell would give.
[[nodiscard]] inline int become(std::vector<std::string> words) {
    std::signal(SIGPIPE, SIG_DFL);
    auto argv = entropy::detail::pointers(words);
    ::execvp(argv.front(), argv.data());
    const int code = errno;
    note("cannot start " + words.front() + ": " + std::generic_category().message(code));
    return code == ENOENT ? 127 : 126;
}
inline std::string script_file(std::string_view name) { return std::string("/usr/lib/entropy/capture/entropy-").append(name); }
[[nodiscard]] inline int become_script(std::string_view name, Texts words) { return become(with({script_file(name)}, words)); }

// What WORDS print, without the line ends behind it; nothing when they fail, take longer than TIME or print more than they may.
inline std::optional<std::string> said_by(std::vector<std::string> words, std::chrono::milliseconds time = std::chrono::seconds(5), std::string input = {}) {
    auto answer = entropy::run({.words = std::move(words), .time = time, .input = std::move(input), .answer = true});
    if (!answer || answer->code) return std::nullopt;
    std::erase(answer->text, '\0');
    while (answer->text.ends_with('\n')) answer->text.pop_back();
    return std::move(answer->text);
}
// The words of the desktop's catalog in the person's language.
inline std::string word(std::string_view key, std::vector<std::string> more = {}) {
    more.insert(more.begin(), {"entropy-i18n", "capture." + std::string(key)});
    return said_by(std::move(more)).value_or(std::string(key));
}
// A notice, by the program that sends them all.
inline void notice(std::vector<std::string> words) {
    words.insert(words.begin(), "entropy-notification-send");
    if (auto done = entropy::run({.words = std::move(words), .time = std::chrono::seconds(10)}); !done) note(done.error().text);
}

}
