// Author: etonedemid
// Programs that the commands run as their scripts did: with our terminal, in our group, or saying everything at once.
#pragma once
#include "common.hpp"
#include <ctime>

namespace entropy::net {

using namespace std::chrono_literals;

// Signals that end a command which has something to put right first.
inline volatile std::sig_atomic_t stopped = 0;
inline void note_stop(int number) { stopped = number; }
inline void catch_stops() {
    struct sigaction how{};
    how.sa_handler = note_stop;     // no SA_RESTART: what waits, wakes
    for (int number : {SIGINT, SIGTERM, SIGHUP}) ::sigaction(number, &how, nullptr);
}
// False when a signal came.
inline bool pause_for(std::chrono::milliseconds time) {
    for (; !stopped && time > 0ms; time -= 50ms) {
        const timespec moment{0, std::min<std::chrono::nanoseconds>(time, 50ms).count()};
        ::nanosleep(&moment, nullptr);
    }
    return !stopped;
}

struct Launch {
    std::vector<std::string> words;
    const Fd *both = nullptr;       // its output and errors
    bool quiet = false;             // or nowhere
    bool own_session = false;
};
// Starts and does not wait. It stays in our group, as a script's "&" does.
inline Result<pid_t> launch(Launch what) {
    detail::Plan plan;
    if (what.both) plan.put(*what.both, 1), plan.put(*what.both, 2);
    else if (what.quiet) plan.nothing(0, O_RDONLY), plan.nothing(1, O_WRONLY), plan.nothing(2, O_WRONLY);
    sigset_t usual;
    ::sigemptyset(&usual);
    for (int s : {SIGPIPE, SIGINT, SIGTERM, SIGHUP}) ::sigaddset(&usual, s);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setflags(&plan.how, static_cast<short>(POSIX_SPAWN_SETSIGDEF | (what.own_session ? POSIX_SPAWN_SETSID : 0)));
    auto around = detail::surroundings({});
    auto argv = detail::pointers(what.words), envp = detail::pointers(around);
    pid_t pid = -1;
    if (int code = ::posix_spawnp(&pid, what.words.front().c_str(), &plan.files, &plan.how, argv.data(), envp.data())) return failed(code, "cannot start", what.words.front());
    return pid;
}
inline int exit_code(int how) { return WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how); }
// Its exit code; nothing: it still runs.
inline std::optional<int> ended(pid_t pid) {
    int how = 0;
    const pid_t got = ::waitpid(pid, &how, WNOHANG);
    if (got == 0 || (got < 0 && errno == EINTR)) return std::nullopt;
    return got < 0 ? 127 : exit_code(how);
}
inline int wait_for(pid_t pid) {
    int how = 0;
    pid_t got;
    do got = ::waitpid(pid, &how, 0); while (got < 0 && errno == EINTR && !stopped);
    if (got < 0 && stopped) ::kill(pid, static_cast<int>(stopped)), (void)::waitpid(pid, &how, 0);
    return got < 0 && !stopped ? 127 : exit_code(how);
}
// Runs with what we read and write. 127: there is no such program.
inline int through(std::vector<std::string> words, bool quiet_errors = false) {
    if (!quiet_errors) {
        const auto pid = launch({std::move(words)});
        return pid ? wait_for(*pid) : (complain(pid.error().text), 127);
    }
    const auto child = run({.words = std::move(words), .time = 60s, .terminal = true, .answer = true});
    if (!child) return 127;
    out(child->text);
    return child->code;
}

// What a program prints, without the line ends at the end; "" when it cannot be had.
inline std::string said(std::vector<std::string> words, std::chrono::milliseconds time = 10s, int *code = nullptr, const std::vector<std::string> &environment = {}) {
    const auto got = run({.words = std::move(words), .time = time, .environment = environment, .answer = true, .limit = 4U << 20U});
    if (code) *code = got ? got->code : 124;
    std::string text = got ? got->text : std::string();
    while (text.ends_with('\n')) text.pop_back();
    return text;
}
inline std::vector<std::string> lines_of(std::string_view text) {
    std::vector<std::string> all;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        all.emplace_back(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return all;
}
inline int code_of(std::vector<std::string> words, std::chrono::milliseconds time = 30s) {
    const auto got = run({.words = std::move(words), .time = time});
    return got ? got->code : 127;
}

// The words of the user's language, and a notification, as the scripts get them.
inline std::string i18n(std::vector<std::string> words) {
    words.insert(words.begin(), "entropy-i18n");
    return said(std::move(words));
}
inline void notify(std::vector<std::string> words) {
    words.insert(words.begin(), "entropy-notification-send");
    const auto pid = launch({std::move(words)});
    if (pid) (void)wait_for(*pid);
}

}
