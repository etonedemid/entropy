// Author: etonedemid
// Entropy's program for the beginning and the end of the session, and for starting programs (docs/start.md). It answers to its own
// words and to the names of the scripts it took over: each of those is a file that names this program as its interpreter, so the first
// word is then the path of that file.
#include "places.hpp"
#include "start.hpp"
#include <csignal>

using namespace entropy;

namespace start {
namespace {

// A command's name without "entropy-" is ours. "login" and the two of session.cpp are our own.
struct Name {
    std::string_view word;
    int (*run)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"login", login}, {"compositor", compositor}, {"waitenv", wait_environment}, {"launch-shell", launch_shell}, {"restart-shell", restart_shell},
    {"system", leave}, {"system-lock", lock}, {"system-wake", wake}, {"sleep-disabled", sleep_disabled},
    {"hyprland-session-locked", session_locked}, {"hyprland-window-close-all", close_windows}, {"hyprland-focus-app", focus_app},
    {"launch-or-focus", launch_or_focus}, {"launch-or-focus-tui", launch_or_focus_tui},
    {"launch-browser", browser}, {"cmd-browser-handoff", hand_to_browser},
    {"launch-editor", editor}, {"launch-floating-terminal-with-presentation", presentation}, {"show-done", show_done}, {"restart-app", restart_app},
});

constexpr std::string_view help = R"(entropy-start - begins and ends the session, and starts programs

  entropy-start WORD [WORDS...]       the same as entropy-WORD
  entropy-start login                 what Hyprland starts when somebody logs in
  entropy-start --list                every word there is

For example:
  entropy-start system shutdown
  entropy-start launch-browser https://archlinux.org
)";

List self;

int main_of(std::span<char *> arguments) {
    std::vector<std::string> words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-start"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) {
        self = {words.front()};
        words.erase(words.begin());
    }
    // A link of the owner's may call a script by any name: the file that it leads to has ours.
    if (!a_script(called) && !words.empty() && words.front().contains('/') && is_link(words.front()))
        if (std::string to = real_path(words.front()); a_script(base_name(to))) words.front() = std::move(to);
    if (!a_script(called) && !words.empty() && a_script(base_name(words.front()))) {
        called = base_name(words.front());
        self = {words.front()};
        words.erase(words.begin());
    }
    if (a_script(called)) called.erase(0, family.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        if (!words.empty() && words.front() == "--help") called = "--help";     // a question is never the deed
        // Under the name that others look for in the list of processes (entropy-cover, entropy-restart-shell), where that is there.
        if (const std::string script = "/usr/bin/entropy-" + called; is_file(script)) self = {script};
        else self.push_back(called);
    }
    if (called == "--help" || called == "-h" || called == "help") { print(help); return 0; }
    if (called == "--list") {
        for (const auto &name : names) print_line(std::string(name.word));
        return 0;
    }
    auto at = std::ranges::find(names, called, &Name::word);
    if (at == names.end()) { note("entropy-start: there is no \"" + called + "\"; entropy-start --list says what there is"); return 2; }
    // ssh says nothing about it, and then the notices of what we start would have no words in them.
    ::setenv("ENTROPY_PATH", desktop_folder().c_str(), 1);
    return at->run(words);
}

}

const List &ourselves() { return self; }

}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);      // ignored by who started us, it would take away the exit codes of what we start
    try {
        int code = start::main_of(std::span(arguments, static_cast<std::size_t>(count)));
        return start::heard ? code : 1;
    } catch (const std::exception &e) {
        start::note("entropy-start: " + std::string(e.what()));
        return 1;
    }
}
