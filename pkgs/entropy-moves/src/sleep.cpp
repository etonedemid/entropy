// Author: etonedemid
// entropy-system-sleep-lock: locks before the computer sleeps and waits until the screen is locked for good. logind holds the sleep
// only so long, whatever we do, so everything here has a deadline and the whole has one.
#include "moves.hpp"
#include "parse.hpp"
#include <thread>

using namespace entropy;

namespace moves {
namespace {

constexpr milliseconds lock_time{1000}, status_time{500}, clamshell_time{400}, poll_every{100};
// Behind our budget logind has a second or more left. The notice takes no more than this of it, its words and all.
constexpr milliseconds notice_time{700}, words_time{200};
// The lock is asked for, and asked after, once in any case, also where a slow start used the time up.
constexpr milliseconds least_time{300};

// Best effort: Hyprland can stall while a lid moves, and the lid's own binding does this too.
void sync_clamshell(const Deadline *deadline) {
    const auto time = deadline ? std::min(clamshell_time, milliseconds(deadline->left())) : clamshell_time;
    if (time.count() > 0) (void)said({"entropy-hyprland-monitor-clamshell"}, time);
}

// logind sleeps whether or not we succeeded: then this notice, on the screen that is unlocked into, is the only trace.
int unsecured(const std::string &why, const std::string &key, const List &arguments = {}) {
    note("entropy-system-sleep-lock: suspending without a secure lock (" + why + ")");
    const Deadline end(notice_time);
    std::string title = phrase("lock.didNotLock", {}, words_time);
    const std::string body = phrase(key, arguments, words_time);
    if (title.empty()) title = "Screen did not lock before suspend";
    // What holds us holds the sleep: a notice that takes longer goes on without us.
    if (auto child = start({.words = {"entropy-notification-send", "-u", "critical", "-g", "\U000F033E", title, body}}))
        if (!child->wait(end)) child->leave();
    return 1;
}

// One call into the shell, bounded by its own limit and by what is left, but for the LEAST it gets.
std::optional<Said> shell(const Deadline &deadline, milliseconds most, const std::string &verb, milliseconds least = {}) {
    const auto time = std::max(least, std::min(most, milliseconds(deadline.left())));
    if (time.count() <= 0) return std::nullopt;
    const std::string rest = std::to_string(time.count() % 1000);
    const std::string seconds_text = std::to_string(time.count() / 1000) + "." + std::string(3 - rest.size(), '0') + rest;
    return said({"entropy-shell", "lock", verb}, time, false, {"ENTROPY_SHELL_IPC_TIMEOUT=" + seconds_text});
}

}

int sleep_lock(Words words) {
    const auto began = std::chrono::steady_clock::now();
    // "entropy-idle wake open": no password after sleep. The unit does not even start then; this holds for who calls us by hand.
    if (!home().empty() && exists(in_home(".local/state/entropy/open-after-sleep"))) {
        sync_clamshell(nullptr);
        return 0;
    }
    long long budget = 0;
    if (!words.empty()) budget = number<long long>(words.front()).value_or(0);
    if (budget < 1 || budget > budget_cap_ms)
        budget = budget_ms(said({"busctl", "get-property", "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "InhibitDelayMaxUSec"}, seconds(1)).text);
    // Counted from the start: a logind that is slow to answer has been waiting for us all the while.
    const Deadline deadline{milliseconds(budget) - std::chrono::duration_cast<milliseconds>(std::chrono::steady_clock::now() - began)};

    // The lock is asked for before the screens are touched, so that a stuck Hyprland cannot use up the time first.
    const auto request = [&](milliseconds least = {}) {
        const auto answer = shell(deadline, lock_time, "lock", least);
        return !(answer && answer->text == "missing-pam");
    };
    const auto refused = [] { return unsecured("no lock screen is configured", "lock.unlockedNoLockScreen"); };
    if (!request(least_time)) return refused();
    sync_clamshell(&deadline);

    for (milliseconds least = least_time;; least = {}) {
        const auto status = shell(deadline, status_time, "status", least);
        switch (status ? lock_state(status->text) : Lock::idle) {
        case Lock::secure: return 0;
        case Lock::locking: break;
        case Lock::idle:
            if (!request()) return refused();
        }
        if (deadline.over()) break;
        std::this_thread::sleep_for(std::min(poll_every, milliseconds(deadline.left())));
    }
    const std::string time = std::to_string(budget);
    return unsecured("the shell did not secure the session within " + time + "ms", "lock.unlockedTimeout", {time});
}

}
