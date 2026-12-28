// Author: etonedemid
// Handing over to another program: it takes our place, or it runs with our input and output and we wait for it. What is
// rare or odd goes to the script of the same name in /usr/lib/entropy/start: it knows every way there is.
#pragma once
#include "places.hpp"
#include <csignal>
#include <entropy/run.hpp>

namespace start {

inline std::string script_file(std::string_view name) { return std::string("/usr/lib/entropy/start/entropy-").append(name); }

inline std::vector<std::string> with(std::vector<std::string> front, std::span<const std::string> rest) {
    front.insert(front.end(), rest.begin(), rest.end());
    return front;
}

// We are this program from here on. Comes back only when it cannot be started, with the code a shell would give.
// PIPE: what the program does when somebody no longer reads what it writes.
[[nodiscard]] inline int become(std::vector<std::string> words, void (*pipe)(int) = SIG_DFL) {
    std::signal(SIGPIPE, pipe);
    auto argv = entropy::detail::pointers(words);
    ::execvp(argv.front(), argv.data());
    int code = errno;
    note("cannot start " + words.front() + ": " + std::generic_category().message(code));
    return code == ENOENT ? 127 : 126;
}
[[nodiscard]] inline int become_script(std::string_view name, std::span<const std::string> words) { return become(with({script_file(name)}, words)); }

// Runs with our input, output and errors, as in a script, and for as long as it likes: a hook of the owner's may ask something. Its
// code, or 128 and the signal.
[[nodiscard]] inline int pass(std::vector<std::string> words) {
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
[[nodiscard]] inline int pass_script(std::string_view name, std::span<const std::string> words) { return pass(with({script_file(name)}, words)); }

// What WORDS print, without the line ends behind it; nothing when they fail, take longer than TIME or print more than they may.
inline std::optional<std::string> said_by(std::vector<std::string> words, std::chrono::milliseconds time = std::chrono::seconds(5), std::vector<std::string> around = {}) {
    auto answer = entropy::run({.words = std::move(words), .time = time, .environment = std::move(around), .answer = true});
    if (!answer || answer->code) return std::nullopt;
    while (answer->text.ends_with('\n')) answer->text.pop_back();
    return std::move(answer->text);
}

// Started, and it goes on without us: in a session of its own, so that it outlives the terminal it came from.
inline bool start_apart(std::span<const std::string> words) {
    auto child = entropy::start({.words = with({"setsid"}, words)});
    if (!child) return false;
    child->leave();
    return true;
}

// JOB runs behind, and the caller has its answer: whoever reads what we print does not wait for it.
template <class Job> void behind(Job job) {
    pid_t child = ::fork();
    if (child > 0) return;
    if (child == 0)
        if (entropy::Fd nothing(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)); nothing)
            for (int fd : {0, 1, 2}) (void)::dup2(nothing.get(), fd);
    job();
    if (child == 0) ::_exit(0);
}

}
