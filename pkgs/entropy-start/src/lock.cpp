// Author: etonedemid
// Locking, and waking after a pause.
#include "pass.hpp"
#include "program.hpp"
#include "start.hpp"
#include "windows.hpp"
#include <entropy/shell.hpp>
#include <sys/file.h>

using namespace entropy;

namespace start {
namespace {

// The folder for locks, when it is ours alone: in /tmp somebody else could have made one of this name.
std::string own_folder() {
    std::string folder = environment("XDG_RUNTIME_DIR");
    if (folder.empty()) {
        folder = "/tmp/entropy-" + std::to_string(::geteuid());
        (void)::mkdir(folder.c_str(), 0700);
        if (auto is = status(folder, false); is && S_ISDIR(is->st_mode) && is->st_uid == ::geteuid()) (void)::chmod(folder.c_str(), 0700);
    }
    auto is = status(folder, false);
    return is && S_ISDIR(is->st_mode) && is->st_uid == ::geteuid() && (is->st_mode & 07777U) == 0700 ? folder : std::string();
}

// `1password --lock` may leave all of its helpers behind when nobody stops it, and one of it is enough.
void lock_passwords() {
    const std::string folder = own_folder();
    if (folder.empty() || program("1password").empty() || processes([](const std::string &one) { return text_of(one + "/comm", 256) == "1password\n"; }).empty()) return;
    behind([&] {
        const Fd held(open_raw(AT_FDCWD, folder + "/entropy-1password-lock.lock", O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK, 0600));
        auto is = held ? status(held.get()) : std::nullopt;
        if (!is || !S_ISREG(is->st_mode) || ::flock(held.get(), LOCK_EX | LOCK_NB)) return;
        (void)run({.words = {"1password", "--lock"}, .time = std::chrono::seconds(3)});
    });
}

// Nothing plays behind the lock. The screensaver hides the pointer, and one that is stopped must not leave it hidden.
void stop_screensaver() {
    constexpr std::string_view name = "/usr/lib/entropy/entropy-screensaver";
    std::vector<Program> playing;
    for (pid_t one : processes([&](const std::string &folder) { return words_of(folder).contains(name); }))
        if (Program saver(one, false); saver.send(SIGTERM)) playing.push_back(std::move(saver));
    if (playing.empty()) return;
    if (!all_ended(playing, Deadline(std::chrono::seconds(1))))
        for (const auto &one : playing) one.send(SIGKILL);
    auto said = hyprland_ask("/eval hl.config({ cursor = { invisible = false } })");
    if (!said || trim(std::string_view(*said)) != "ok") (void)hyprland_ask("/keyword cursor:invisible false");
}

}

int lock(Words) {
    auto said = Shell().call({"lock", "lock"}, std::chrono::seconds(5));
    // The first layout, so that the password can be typed.
    (void)hyprland_ask("/switchxkblayout all 0");
    lock_passwords();
    stop_screensaver();
    if (said && *said == "ok") return 0;
    note("The screen is not locked: " + (!said ? said.error().text : *said == "missing-pam" ? "there is no way to check a password" : "the shell could not lock it"));
    return 1;
}

int wake(Words) {
    // A key has woken us and somebody waits. The keys' light does not depend on the screen; what the lid says does.
    auto keys = begin({"entropy-brightness-keyboard", "restore"});
    auto screen = begin({"entropy-brightness-display", "on"});
    const Deadline enough(std::chrono::seconds(20));
    for (auto *one : {&screen, &keys}) {
        if (!*one) { note(one->error().text); continue; }
        if ((*one)->ended(enough)) (void)(*one)->code();
    }
    (void)finish({"entropy-hyprland-monitor-clamshell"}, std::chrono::seconds(20), true);
    return 0;
}

int sleep_disabled(Words) { return is_file(or_else("ENTROPY_SLEEP_CONFIG_DIR", "/etc/systemd/sleep.conf.d") + "/entropy-sleep-disabled.conf") ? 0 : 1; }

// Hyprland does not say it straight, but a lock is one of the reasons why a monitor cannot show one window alone, and stays that when
// the locker has died. 0: locked, 1: not, 2: nobody can tell. On a monitor without a workspace Hyprland stops at that and never comes
// to the lock.
int session_locked(Words) {
    auto said = hyprland_ask("j/monitors", std::chrono::seconds(5));
    auto all = said ? json_of(*said) : std::nullopt;
    if (!all || all->type != Json::Array) return 2;
    int out = 2;
    for (const Json &monitor : all->items) {
        const Json &reasons = monitor["solitaryBlockedBy"];
        auto has = [&](std::string_view name) { return std::ranges::any_of(reasons.items, [&](const Json &one) { return one.is_string() && one.text == name; }); };
        if (has("LOCK")) return 0;
        if (!has("WORKSPACE")) out = 1;
    }
    return out;
}

}
