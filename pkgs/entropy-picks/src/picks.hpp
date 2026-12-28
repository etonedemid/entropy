// Entropy's pickers and the small helpers behind the menu (docs/picks.md). main.cpp says which name runs which of these.
#pragma once
#include "parse.hpp"
#include <csignal>
#include <entropy/run.hpp>
#include <span>
#include <sys/prctl.h>

namespace picks {

using Words = std::span<const std::string>;
using List = std::vector<std::string>;
using entropy::environment;
using std::chrono::milliseconds;
using std::chrono::seconds;

// The order of `sort`: the language's, then the bytes. (images.cpp)
bool in_order(const std::string &a, const std::string &b);
// -- menus.cpp
int menu_select(Words);
int menu_timezone(Words);
int menu_region_formats(Words);
int menu_share(Words);
int menu_file(Words);
// -- icons.cpp, for the shell's app lists
int icon_index(Words);
int drive_select(Words);
int notification_wait(Words);
int file_select(Words);
// -- images.cpp
int menu_images(Words);
int theme_bg_cache(Words);
int theme_bg_generate(Words);
int theme_available(Words);
// -- plugins.cpp
int plugin_list(Words);
int plugin_catalog(Words);
int plugin_add(Words);
int plugin_remove(Words);
int plugin_clone(Words);
int menu_plugin(Words);
// -- apps.cpp
int launch_versions(Words);
int remove_launcher_entry(Words);
int focus_webapp(Words);
int launch_about(Words);
// -- transcode.cpp, mime.cpp
int transcode(Words);
int editor_mimetypes(Words);

// ---- what they share ---------------------------------------------------------------------------------------------------------

// Lists and answers of other programs are some kilobytes; this is far above any.
inline constexpr std::size_t text_limit = 8U << 20U;
// What waits for a person has a deadline too: a day.
inline constexpr auto a_day = std::chrono::hours(24);

inline std::string home() { return environment("HOME"); }
inline std::string in_home(std::string_view path) { return (home() + "/").append(path); }
inline std::string or_else(const char *name, std::string_view otherwise) {
    std::string value = environment(name, 1U << 16U);
    return value.empty() ? std::string(otherwise) : value;
}
inline std::string desktop_folder() { return environment("ENTROPY_PATH"); }

inline void note(std::string_view text) { (void)entropy::write_all(2, std::string(text) + "\n", "a note"); }
inline bool heard = true;       // everything we printed found its way out
inline void print(std::string_view text) { heard = entropy::write_all(1, text, "the answer").has_value() && heard; }
inline void print_line(std::string text) { print(text += '\n'); }

// Ctrl-C and the like: a program that has something to clean up takes the signal, ends its waiting, cleans and then dies of it.
inline volatile std::sig_atomic_t stopped_by = 0;
inline void catch_signals() {
    struct sigaction take{};
    take.sa_handler = [](int which) { stopped_by = which; };
    for (int s : {SIGINT, SIGTERM, SIGHUP}) {
        struct sigaction had{};
        if (!::sigaction(s, nullptr, &had) && had.sa_handler != SIG_IGN) ::sigaction(s, &take, nullptr);
    }
}
inline void nap(milliseconds time) {
    const timespec moment{static_cast<time_t>(time.count() / 1000), static_cast<long>(time.count() % 1000 * 1'000'000)};
    ::nanosleep(&moment, nullptr);
}

inline List with(List front, Words rest) {
    front.insert(front.end(), rest.begin(), rest.end());
    return front;
}
inline std::string chomp(std::string text) {      // as $(...) does
    while (text.ends_with('\n')) text.pop_back();
    return text;
}

// Runs with our input, output and errors and for as long as it likes, as in a script: git, gum, ffmpeg, a password.
// QUIET sends what it prints to nowhere.
inline int pass(List words, bool quiet = false) {
    entropy::detail::Plan plan;
    if (quiet) plan.nothing(1, O_WRONLY);
    sigset_t usual;
    ::sigemptyset(&usual);
    for (int s : {SIGPIPE, SIGINT, SIGTERM, SIGHUP}) ::sigaddset(&usual, s);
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
    int code = 127;     // 127 too for one that did not start, took too long or said too much
    std::string text;   // without the line ends behind it, as $(...) gives it
};
// $(...): its errors go where ours go, unless HUSH. INPUT is what it reads; without one it reads what we read.
inline Said said(List words, std::string input = {}, bool hush = false, milliseconds time = seconds(30)) {
    const bool ours = input.empty();
    auto answer = entropy::run({.words = std::move(words), .time = time, .input = std::move(input), .terminal = ours || time >= a_day, .answer = true, .complain = !hush, .limit = text_limit});
    if (!answer) { if (!hush) note(answer.error().text); return {}; }
    return {answer->code, chomp(std::move(answer->text))};
}
inline std::string phrase(const std::string &key, const List &arguments = {}) {
    List words{"entropy-i18n", key};
    words.insert(words.end(), arguments.begin(), arguments.end());
    return said(words, {}, false, seconds(5)).text;
}

// We are that program from here on. Comes back only when it cannot be started, with the code a shell would give.
[[nodiscard]] inline int become(List words) {
    std::signal(SIGPIPE, SIG_DFL);
    auto argv = entropy::detail::pointers(words);
    ::execvp(argv.front(), argv.data());
    const int code = errno;
    note("cannot start " + words.front() + ": " + std::generic_category().message(code));
    return code == ENOENT ? 127 : 126;
}
[[nodiscard]] inline int become_script(std::string_view name, Words words) {
    return become(with({std::string("/usr/lib/entropy/picks/entropy-").append(name)}, words));
}

}
