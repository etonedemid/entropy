// Author: etonedemid
// Programs as sysu.run starts them: beside us in our own group, so that Ctrl-C reaches them too, both what they print and what they
// complain about kept, and ended when their time is over.
#pragma once
#include "../command/asked.hpp"
#include "signals.hpp"
#include <functional>

namespace command {

struct Heard {
    int code = 0;
    std::string out, err;
    bool unheard = false;       // not there, too slow, or stopped: ERR says so in our words
};

// What we ignore for ourselves. What we were told to ignore, as nohup does it with a closed window, holds for what we start as well.
inline void usual_signals(entropy::detail::Plan &plan) {
    sigset_t usual;
    ::sigemptyset(&usual);
    for (int s : {SIGPIPE, SIGXFSZ}) ::sigaddset(&usual, s);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setflags(&plan.how, POSIX_SPAWN_SETSIGDEF);
}

// With TAKE what it prints goes there as it comes, and none of it is kept.
inline Heard ask(std::vector<std::string> words, std::chrono::seconds time, std::size_t limit = 1UZ << 29U, const std::function<void(std::string_view)> &take = {}) {
    const std::string name = words.front();
    words.front() = tool(name);
    entropy::detail::Plan plan;
    plan.nothing(0, O_RDONLY);
    std::array<Fd, 2> ours, theirs;
    for (std::size_t i = 0; i < 2; ++i) {
        std::array<int, 2> ends{};
        if (::pipe2(ends.data(), O_CLOEXEC)) return {126, {}, std::generic_category().message(errno), true};
        ours.at(i) = Fd(ends[0]);
        theirs.at(i) = Fd(ends[1]);
        plan.put(theirs.at(i), static_cast<int>(i) + 1);
    }
    usual_signals(plan);
    auto around = entropy::detail::surroundings({"LC_ALL=C.UTF-8"});
    auto argv = entropy::detail::pointers(words), envp = entropy::detail::pointers(around);
    pid_t pid = -1;
    if (const int code = ::posix_spawnp(&pid, words.front().c_str(), &plan.files, &plan.how, argv.data(), envp.data()))
        return code == ENOENT ? Heard{127, {}, name + " is not installed", true} : Heard{126, {}, std::generic_category().message(code), true};
    Child child(pid, false);
    for (Fd &end : theirs) end.reset();
    const Deadline deadline(time);
    Heard out;
    std::vector<char> buffer(1UZ << 16U);
    while (ours[0] || ours[1]) {
        std::array<pollfd, 2> ends{{{ours[0].get(), POLLIN, 0}, {ours[1].get(), POLLIN, 0}}};
        const int n = ::poll(ends.data(), ends.size(), deadline.left());
        if (is_stopped()) return {130, {}, "stopped", true};
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return {124, {}, name + " did not finish within " + std::to_string(time.count()) + " s", true};
        for (std::size_t i = 0; i < 2; ++i) {
            if (!ends.at(i).revents) continue;
            const ssize_t got = ::read(ours.at(i).get(), buffer.data(), buffer.size());
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) { ours.at(i).reset(); continue; }
            std::string &into = i ? out.err : out.out;
            if (take && !i) { take({buffer.data(), static_cast<std::size_t>(got)}); continue; }
            into.append(buffer.data(), static_cast<std::size_t>(got));
            if (into.size() > limit) return {125, {}, name + " said more than it may", true};
        }
    }
    auto code = child.wait(deadline);
    if (!code) return {124, {}, name + " did not finish within " + std::to_string(time.count()) + " s", true};
    out.code = *code;
    return out;
}

// A program that has the person's terminal. Its exit status; 127 when it is not there.
inline int on_terminal(std::vector<std::string> words) {
    words.front() = tool(words.front());
    entropy::detail::Plan plan;
    usual_signals(plan);
    auto argv = entropy::detail::pointers(words);
    pid_t pid = -1;
    if (::posix_spawnp(&pid, words.front().c_str(), &plan.files, &plan.how, argv.data(), ::environ)) return 127;
    int how = 0;
    pid_t got;
    do got = ::waitpid(pid, &how, 0); while (got < 0 && errno == EINTR);
    return got < 0 ? 127 : WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
}

}
