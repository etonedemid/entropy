// Author: etonedemid
// Heavy work that nobody waits for lets a game finish first and is done right after it.  ExecStartPre=-+/usr/lib/entropy/after-game %N
// It looks once a minute, for at most 12 hours. Whatever goes wrong here, the work is not held up by it.
#include <entropy/files.hpp>
#include <entropy/json.hpp>
#include <csignal>
#include <ctime>

using namespace entropy;

namespace {

constexpr int looks = 12 * 60;

std::string place(const char *name, std::string_view usual) {
    const std::string other = environment(name);        // a test has its own
    return other.empty() ? std::string(usual) : other;
}
std::string comm_of(const std::string &proc, std::string_view pid) {
    const std::string name = text_of(proc + "/" + std::string(pid) + "/comm", 64);
    return std::string(trim(std::string_view(name)));
}
bool is_pid(std::string_view s) { return !s.empty() && std::ranges::all_of(s, is_digit); }

// The warden of each session knows its games. What it wrote counts while it lives (docs/warden.md).
bool game_runs() {
    static const std::string proc = place("ENTROPY_PROC", "/proc"), sessions = place("ENTROPY_SESSIONS", "/run/user");
    for (const Entry &session : entries(sessions)) {
        const std::string own = sessions + "/" + session.name + "/entropy", number = text_of(own + "/entropyd.pid", 64);
        const std::string_view pid = trim(std::string_view(number));
        if (!is_pid(pid) || comm_of(proc, pid) != "entropyd") continue;
        const auto said = Json::parse(text_of(own + "/gpu.json", 1U << 20U));
        const Json running = said ? (*said)["game"]["running"] : Json();
        if (running.type == Json::Bool && running.flag) return true;
    }
    return std::ranges::any_of(entries(proc), [](const Entry &e) { return is_pid(e.name) && comm_of(proc, e.name) == "cold_start"; });
}

// The timer counts its work as done from the moment it began. While this waits, its mark on the disk says that it was long ago: then the
// work comes at the next start, when the computer goes off before the game ends, however that happens.
void mark(std::string_view unit, bool done) {
    if (unit.empty() || unit.contains('/')) return;
    const std::string path = place("ENTROPY_STAMPS", "/var/lib/systemd/timers") + "/stamp-" + std::string(unit) + ".timer";
    const timespec when = done ? timespec{.tv_sec = 0, .tv_nsec = UTIME_NOW} : timespec{.tv_sec = 86400, .tv_nsec = 0};
    const std::array<timespec, 2> both{when, when};
    (void)::utimensat(AT_FDCWD, path.c_str(), both.data(), AT_SYMLINK_NOFOLLOW);
}

void tell(const std::string &line) { (void)write_all(1, line + "\n", "the journal"); }

}

int main(int count, char **arguments) {
    try {
        const auto step = std::clamp(number<long>(environment("ENTROPY_STEP")).value_or(60'000), 1L, 60'000L);
        const timespec pause{.tv_sec = step / 1000, .tv_nsec = step % 1000 * 1'000'000};
        sigset_t end;
        ::sigemptyset(&end);
        for (int s : {SIGTERM, SIGINT, SIGHUP}) ::sigaddset(&end, s);
        ::sigprocmask(SIG_BLOCK, &end, nullptr);
        const std::string unit = count > 1 ? *std::next(arguments) : "";
        int waited = 0;
        for (; waited < looks && game_runs(); ++waited) {
            if (!waited) mark(unit, false), tell("a game runs. This begins after it.");
            if (::sigtimedwait(&end, nullptr, &pause) >= 0) return 1;
        }
        if (waited) mark(unit, true), tell("begins after " + std::to_string(waited) + " min.");
    } catch (...) {}
    return 0;
}
