// Author: etonedemid
// Other programs that we keep an eye on, ours or not. The kernel's handle names one process for good: a number that is used again
// never gets our signal.
#pragma once
#include "places.hpp"
#include <csignal>
#include <entropy/run.hpp>
#include <functional>
#include <thread>
#include <initializer_list>
#include <sys/signalfd.h>

namespace start {

class Program {
    pid_t pid = -1;
    entropy::Fd handle;
    bool ours = false;      // our child, whose code is ours to take
public:
    Program() = default;
    Program(pid_t number, bool child) : pid(number), handle(static_cast<int>(::syscall(SYS_pidfd_open, number, 0U))), ours(child) {}
    [[nodiscard]] pid_t number() const { return pid; }
    [[nodiscard]] int fd() const { return handle.get(); }
    explicit operator bool() const { return static_cast<bool>(handle); }
    bool send(int signal) const { return handle && !::pidfd_send_signal(handle.get(), signal, nullptr, 0); }
    [[nodiscard]] bool ended(const entropy::Deadline &deadline) const {
        if (!handle) return true;
        pollfd ends{handle.get(), POLLIN, 0};
        int n;
        do n = ::poll(&ends, 1, deadline.left()); while (n < 0 && errno == EINTR);
        return n > 0;
    }
    // The code of a child that has ended, or 128 and the signal.
    int code() {
        int how = 0;
        pid_t got = -1;
        if (ours) do got = ::waitpid(pid, &how, 0); while (got < 0 && errno == EINTR);
        ours = false;
        return got < 0 ? 127 : WIFEXITED(how) ? WEXITSTATUS(how) : 128 + WTERMSIG(how);
    }
};

// All of them within DEADLINE?
inline bool all_ended(const std::vector<Program> &programs, const entropy::Deadline &deadline) {
    return std::ranges::all_of(programs, [&](const Program &program) { return program.ended(deadline); });
}

// Starts WORDS with our input and output, and with the usual signals whatever we do with ours.
entropy::Result<Program> begin(std::vector<std::string> words, const std::vector<std::string> &around = {}, bool quiet = false);
// The same, for a program that gets so much time and no more: its code, or an error.
entropy::Result<int> finish(std::vector<std::string> words, std::chrono::milliseconds time, bool quiet = false);

// Processes of this user for which FITS says yes, by their number.
std::vector<pid_t> processes(const std::function<bool(const std::string &folder)> &fits);
// The words of a process, each with a zero behind it. For looking into, never for showing: some programs get secrets that way.
std::string words_of(const std::string &folder);
long parent_of(pid_t process);

// Signals that come as something to read, one after the other, and not in the middle of our work.
class Signals {
    entropy::Fd fd;
public:
    explicit Signals(std::initializer_list<int> which) {
        sigset_t set;
        ::sigemptyset(&set);
        for (int one : which) ::sigaddset(&set, one);
        ::pthread_sigmask(SIG_BLOCK, &set, nullptr);
        fd = entropy::Fd(::signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK));
    }
    [[nodiscard]] int get() const { return fd.get(); }
    [[nodiscard]] bool came(const entropy::Deadline &deadline) const {
        pollfd ends{fd.get(), POLLIN, 0};
        int n;
        do n = ::poll(&ends, 1, deadline.left()); while (n < 0 && errno == EINTR);
        return n > 0;
    }
};

// A line in the journal under NAME, where people look for it; on our errors where there is no journal.
void journal(std::string_view name, const std::string &line);

}
