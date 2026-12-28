// Author: etonedemid
#include "program.hpp"
#include <entropy/socket.hpp>

using namespace entropy;

namespace start {

Result<Program> begin(std::vector<std::string> words, const std::vector<std::string> &around, bool quiet) {
    if (words.empty()) return fail("no program to start");
    detail::Plan plan;
    sigset_t usual, none;
    ::sigemptyset(&usual);
    ::sigemptyset(&none);
    for (int one : {SIGPIPE, SIGALRM, SIGINT, SIGTERM, SIGHUP, SIGCHLD}) ::sigaddset(&usual, one);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setsigmask(&plan.how, &none);
    ::posix_spawnattr_setflags(&plan.how, static_cast<short>(POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK));
    if (quiet) plan.nothing(0, O_RDONLY), plan.nothing(1, O_WRONLY), plan.nothing(2, O_WRONLY);
    auto env = detail::surroundings(around);
    auto argv = detail::pointers(words), envp = detail::pointers(env);
    pid_t child = -1;
    if (int code = ::posix_spawnp(&child, argv.front(), &plan.files, &plan.how, argv.data(), envp.data())) return failed(code, "cannot start", words.front());
    return Program(child, true);
}

Result<int> finish(std::vector<std::string> words, std::chrono::milliseconds time, bool quiet) {
    const std::string name = words.empty() ? std::string() : words.front();
    auto program = begin(std::move(words), {}, quiet);
    if (!program) return std::unexpected(std::move(program.error()));
    if (!program->ended(Deadline(time))) {
        program->send(SIGTERM);
        if (!program->ended(Deadline(std::chrono::seconds(1)))) program->send(SIGKILL);
        (void)program->code();
        return fail(name + " took too long and was stopped");
    }
    return program->code();
}

std::vector<pid_t> processes(const std::function<bool(const std::string &folder)> &fits) {
    std::vector<pid_t> out;
    for (const auto &entry : entries("/proc")) {
        auto pid = number<pid_t>(entry.name);
        if (!pid || *pid < 2 || *pid == ::getpid()) continue;
        const std::string folder = "/proc/" + entry.name;
        if (auto owner = status(folder); owner && owner->st_uid == ::geteuid() && fits(folder)) out.push_back(*pid);
    }
    return out;
}

std::string words_of(const std::string &folder) { return text_of(folder + "/cmdline", text_limit); }

long parent_of(pid_t process) {
    const std::string text = text_of("/proc/" + std::to_string(process) + "/status", 1U << 16U);
    for (std::string_view line : lines(text))
        if (line.starts_with("PPid:")) return number<long>(trim(line.substr(5))).value_or(0);
    return 0;
}

void journal(std::string_view name, const std::string &line) {
    // One datagram of NAME=value lines, as systemd's journal takes them. A line of ours has no line end in it.
    std::string clean = line;
    std::ranges::replace(clean, '\n', ' ');
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    constexpr std::string_view path = "/run/systemd/journal/socket";
    std::ranges::copy(path, std::span(address.sun_path).begin());
    const std::string message = "MESSAGE=" + clean + "\nPRIORITY=5\nSYSLOG_IDENTIFIER=" + std::string(name) + "\n";
    Fd to(::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!to || ::sendto(to.get(), message.data(), message.size(), MSG_NOSIGNAL, reinterpret_cast<const sockaddr *>(&address), sizeof address) < 0) note(std::string(name) + ": " + clean);
}

}
