// Author: etonedemid
// Other programs: started with a list of words, never through a shell, with one deadline for all of it. A program that is
// over its time is stopped with everything it started.
#pragma once
#include "error.hpp"
#include "files.hpp"
#include "owned.hpp"
#include <csignal>
#include <poll.h>
#include <span>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/pidfd.h>
#include <sys/syscall.h>
#include <sys/wait.h>

namespace entropy {

struct Command {
    std::vector<std::string> words{};               // the program, looked for in PATH, and what it gets
    std::chrono::milliseconds time{5000};
    std::string input{};                            // what it reads; nothing: /dev/null
    std::vector<std::string> environment{};         // NAME=value, on top of ours
    bool terminal = false;                          // it reads what we read, and may ask there for a password
    bool answer = false;                            // what it prints is wanted; else it goes to /dev/null
    bool complain = false;                          // its errors go where ours go
    std::string log{};                              // or all it says to the end of this file
    std::size_t limit = 1U << 20U;
};

class Child {
    pid_t pid = -1;
    Fd handle;      // the kernel's name for this very process: a number that is used again never gets our signal
    bool group = false;

    void stop() {
        if (group) ::kill(-pid, SIGKILL);
        if (handle) ::pidfd_send_signal(handle.get(), SIGKILL, nullptr, 0);
        else ::kill(pid, SIGKILL);      // no descriptor was left for it. Until reap() the number is still its own
    }
    int reap() {
        int how = 0;
        pid_t got;
        do got = ::waitpid(pid, &how, 0); while (got < 0 && errno == EINTR);
        pid = -1;
        if (got < 0) return 127;    // somebody else has its code: it does not count as a success
        return WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
    }
public:
    Fd out;         // what it prints, when that was asked for

    Child(pid_t process, bool own_group) : pid(process), handle(static_cast<int>(::syscall(SYS_pidfd_open, process, 0U))), group(own_group) {}
    Child(Child &&from) noexcept : pid(std::exchange(from.pid, -1)), handle(std::move(from.handle)), group(from.group), out(std::move(from.out)) {}
    Child &operator=(Child &&) = delete;
    Child(const Child &) = delete;
    Child &operator=(const Child &) = delete;
    ~Child() { if (pid > 0) { stop(); (void)reap(); } }

    // Its exit code, 128 and the signal, or an error when its time is over: then it is stopped as soon as this object goes, unless
    // leave() lets it go on.
    Result<int> wait(const Deadline &deadline) {
        for (;;) {
            pollfd ends{handle.get(), POLLIN, 0};
            const int n = ::poll(&ends, 1, handle ? deadline.left() : std::min(deadline.left(), 5));
            if (n > 0) return reap();
            if (n < 0 && errno != EINTR) return failed(errno, "cannot wait for", "it");
            siginfo_t ended{};
            if (!handle && (::waitid(P_PID, static_cast<id_t>(pid), &ended, WEXITED | WNOHANG | WNOWAIT) || ended.si_pid)) return reap();
            if (deadline.over()) return fail("took too long");
        }
    }
    // It goes on without us.
    void leave() { pid = -1; }
};

namespace detail {
// posix_spawn's two lists, which have to be taken apart again.
class Plan {
public:
    posix_spawn_file_actions_t files{};
    posix_spawnattr_t how{};
    Plan() { ::posix_spawn_file_actions_init(&files); ::posix_spawnattr_init(&how); }
    ~Plan() { ::posix_spawn_file_actions_destroy(&files); ::posix_spawnattr_destroy(&how); }
    Plan(const Plan &) = delete;
    Plan &operator=(const Plan &) = delete;
    void put(const Fd &from, int to) { ::posix_spawn_file_actions_adddup2(&files, from.get(), to); }
    void nothing(int to, int flags) { ::posix_spawn_file_actions_addopen(&files, to, "/dev/null", flags, 0); }
    void end_of(const std::string &file, int to) { ::posix_spawn_file_actions_addopen(&files, to, file.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666); }
};
inline std::vector<char *> pointers(std::vector<std::string> &texts) {
    std::vector<char *> out;
    out.reserve(texts.size() + 1);
    for (auto &t : texts) out.push_back(t.data());
    out.push_back(nullptr);
    return out;
}
inline std::vector<std::string> surroundings(const std::vector<std::string> &more) {
    std::vector<std::string> out;
    for (char **at = ::environ; at && *at; at = std::next(at)) {
        std::string_view had(*at);
        std::string_view name = had.substr(0, had.find('=') + 1);
        if (std::ranges::none_of(more, [&](const std::string &m) { return !name.empty() && m.starts_with(name); })) out.emplace_back(had);
    }
    out.insert(out.end(), more.begin(), more.end());
    return out;
}
}

inline Result<Child> start(const Command &c) {
    if (c.words.empty()) return fail("no program to start");
    detail::Plan plan;
    Fd in, reads, writes;
    if (!c.input.empty()) {
        in = Fd(::memfd_create("input", MFD_CLOEXEC));
        if (!in) return failed(errno, "cannot keep the input for", c.words.front());
        if (auto done = write_all(in, c.input, "the input"); !done) return std::unexpected(std::move(done.error()));
        ::lseek(in.get(), 0, SEEK_SET);
        plan.put(in, 0);
    } else if (!c.terminal) plan.nothing(0, O_RDONLY);
    if (c.answer) {
        std::array<int, 2> ends{};
        if (::pipe2(ends.data(), O_CLOEXEC)) return failed(errno, "cannot listen to", c.words.front());
        reads = Fd(ends[0]);
        writes = Fd(ends[1]);
        plan.put(writes, 1);
    } else plan.nothing(1, O_WRONLY);
    if (!c.log.empty()) plan.end_of(c.log, 1), plan.end_of(c.log, 2);
    else if (!c.complain) plan.nothing(2, O_WRONLY);
    // What we do with signals is ours; and its own group, so that the whole of it can be stopped. Not where it may ask the
    // terminal, which speaks only to the group in front.
    sigset_t usual;
    ::sigemptyset(&usual);
    for (int s : {SIGPIPE, SIGALRM, SIGINT, SIGTERM, SIGHUP}) ::sigaddset(&usual, s);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setpgroup(&plan.how, 0);
    ::posix_spawnattr_setflags(&plan.how, static_cast<short>(POSIX_SPAWN_SETSIGDEF | (c.terminal ? 0 : POSIX_SPAWN_SETPGROUP)));

    auto words = c.words;
    auto around = detail::surroundings(c.environment);
    auto argv = detail::pointers(words), envp = detail::pointers(around);
    pid_t pid = -1;
    if (int code = ::posix_spawnp(&pid, words.front().c_str(), &plan.files, &plan.how, argv.data(), envp.data())) return failed(code, "cannot start", c.words.front());
    Child child(pid, !c.terminal);
    child.out = std::move(reads);
    return child;
}

struct Answer {
    int code = 0;
    std::string text;
};
inline Result<Answer> run(const Command &c) {
    auto child = start(c);
    if (!child) return std::unexpected(std::move(child.error()));
    Deadline deadline(c.time);
    Answer answer;
    std::array<char, 1U << 14U> buffer;
    while (child->out) {
        pollfd ends{child->out.get(), POLLIN, 0};
        int n = ::poll(&ends, 1, deadline.left());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return fail(c.words.front() + " took too long and was stopped");   // by its destructor
        ssize_t got = ::read(child->out.get(), buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        answer.text.append(buffer.data(), static_cast<std::size_t>(got));
        if (answer.text.size() > c.limit) return fail(c.words.front() + " printed more than it may");
    }
    auto code = child->wait(deadline);
    if (!code) return fail(c.words.front() + " " + code.error().text + " and was stopped");
    answer.code = *code;
    return answer;
}

// Where PATH has it, or "".
inline std::string program(const std::string &name) {
    auto usable = [](const std::string &path) { return is_file(path) && !::access(path.c_str(), X_OK); };
    if (name.contains('/')) return usable(name) ? name : std::string();
    std::string path = environment("PATH", 1U << 16U);
    for (std::string_view rest = path; !rest.empty();) {
        std::string_view folder = rest.substr(0, rest.find(':'));
        rest.remove_prefix(std::min(rest.size(), folder.size() + 1));
        if (std::string full = std::string(folder) + "/" + name; !folder.empty() && usable(full)) return full;
    }
    return {};
}

}
