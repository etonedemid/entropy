// Author: etonedemid
// Entropy's commands for windows, workspaces and the default programs (docs/moves.md). main.cpp says which name runs which of these.
#pragma once
#include <csignal>
#include <entropy/hypr.hpp>
#include <entropy/run.hpp>
#include <span>

namespace moves {

using Words = std::span<const std::string>;
using List = std::vector<std::string>;
using entropy::environment;
using std::chrono::milliseconds;
using std::chrono::seconds;

// -- hypr.cpp
int flag_toggle(Words);
int flag_enabled(Words);
int animations_off(Words);
int window_gaps(Words);
int window_square(Words);
int layout_current(Words);
int layout_default(Words);
int layout_toggle(Words);
int restart_hyprctl(Words);
int software_rendering(Words);
int lock_stranded(Words);
int crash_capture(Words);
// -- defaults.cpp
int default_agent(Words);
int default_dictation(Words);
int default_terminal(Words);
int default_editor(Words);
int default_browser(Words);
// -- screen.cpp
int screensaver(Words);
int webcam_list(Words);
int webcam_resize(Words);
// -- sleep.cpp
int sleep_lock(Words);
// -- keybindings.cpp
int tmux_keys(Words);
int herdr_keys(Words);

// ---- what they share ---------------------------------------------------------------------------------------------------------

// Settings, lists and answers of other programs are some kilobytes; this is far above any.
inline constexpr std::size_t text_limit = 4U << 20U;

inline std::string home() { return environment("HOME"); }
inline std::string in_home(std::string_view path) { return (home() + "/").append(path); }
inline std::string or_else(const char *name, std::string_view otherwise) {
    std::string value = environment(name, 1U << 16U);
    return value.empty() ? std::string(otherwise) : value;
}
inline std::string desktop_folder() { return environment("ENTROPY_PATH"); }
inline std::string state(std::string_view name) { return in_home(".local/state/entropy/").append(name); }
// entropy-toggle-enabled and entropy-hyprland-toggle-enabled.
inline bool switched(std::string_view name) { return entropy::is_file(state("toggles/").append(name)); }
inline bool hypr_switched(std::string_view name) { return entropy::is_file(state("toggles/hypr/").append(name) + ".lua"); }

inline void note(std::string_view text) { (void)entropy::write_all(2, std::string(text) + "\n", "a note"); }
inline bool heard = true;       // everything we printed found its way out
inline void print(std::string_view text) { heard = entropy::write_all(1, text, "the answer").has_value() && heard; }
inline void print_line(std::string text) { print(text += '\n'); }

// Written through links, as the shell's ">" writes: somebody may keep the file among their own. The last one may lead to nothing yet.
inline bool put(std::string path, std::string_view text) {
    for (int links = 0; links < 40 && entropy::is_link(path); ++links) {
        const std::string to = entropy::link_text(path);
        path = to.starts_with('/') ? to : std::string(entropy::folder_of(path)) + "/" + to;
    }
    auto done = entropy::make_folders(std::string(entropy::folder_of(path)));
    if (done) done = entropy::write_file(path, text);
    if (!done) note(done.error().text);
    return done.has_value();
}

inline List with(List front, Words rest) {
    front.insert(front.end(), rest.begin(), rest.end());
    return front;
}
inline std::string script_file(std::string_view name) { return std::string("/usr/lib/entropy/moves/entropy-").append(name); }

// We are that program from here on. Comes back only when it cannot be started, with the code a shell would give.
[[nodiscard]] inline int become(List words) {
    std::signal(SIGPIPE, SIG_DFL);
    auto argv = entropy::detail::pointers(words);
    ::execvp(argv.front(), argv.data());
    const int code = errno;
    note("cannot start " + words.front() + ": " + std::generic_category().message(code));
    return code == ENOENT ? 127 : 126;
}
[[nodiscard]] inline int become_script(std::string_view name, Words words) { return become(with({script_file(name)}, words)); }

// Runs with our input, output and errors and for as long as it likes, as in a script: an installer asks for a password.
[[nodiscard]] inline int pass(List words) {
    entropy::detail::Plan plan;
    sigset_t usual;
    ::sigemptyset(&usual);
    ::sigaddset(&usual, SIGPIPE);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setflags(&plan.how, POSIX_SPAWN_SETSIGDEF);
    auto argv = entropy::detail::pointers(words);
    pid_t child = -1;
    if (int code = ::posix_spawnp(&child, argv.front(), &plan.files, &plan.how, argv.data(), ::environ)) {
        note("cannot start " + words.front() + ": " + std::generic_category().message(code));
        return code == ENOENT ? 127 : 126;
    }
    int how = 0;
    pid_t got;
    do got = ::waitpid(child, &how, 0); while (got < 0 && errno == EINTR);
    if (got < 0) return 127;
    return WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
}

struct Said {
    int code = 127;     // 127 too for one that did not start or took too long
    std::string text;   // without the line ends behind it, as $(...) gives it
};
// Its errors are dropped unless COMPLAIN.
inline Said said(List words, milliseconds time = seconds(5), bool complain = false, List around = {}) {
    auto answer = entropy::run({.words = std::move(words), .time = time, .environment = std::move(around), .answer = true, .complain = complain});
    if (!answer) return {};
    while (answer->text.ends_with('\n')) answer->text.pop_back();
    return {answer->code, std::move(answer->text)};
}
// Waited for, and what it prints goes nowhere.
inline int quiet(List words, milliseconds time = seconds(20)) {
    auto answer = entropy::run({.words = std::move(words), .time = time, .complain = true});
    return answer ? answer->code : 127;
}
inline std::string phrase(const std::string &key, const List &arguments = {}, milliseconds time = seconds(2)) {
    List words{"entropy-i18n", key};
    words.insert(words.end(), arguments.begin(), arguments.end());
    return said(words, time, true).text;
}
// entropy-notification-send -g GLYPH TITLE
inline int notify(std::string_view glyph, const std::string &title) {
    return pass({"entropy-notification-send", "-g", std::string(glyph), title});
}

// Hyprland's answer, or nothing when it cannot be had. hyprctl counts an answer that starts with "error" as a failure.
inline std::optional<std::string> hypr(std::string_view request, milliseconds time = seconds(5)) {
    auto answer = entropy::hyprland_ask(request, time);
    if (!answer) return std::nullopt;
    return std::move(*answer);
}
inline bool took(const std::optional<std::string> &answer) { return answer && !answer->starts_with("error"); }

}
