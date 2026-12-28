// Author: etonedemid
// Entropy's program for the panels of screens, power and sound (docs/panels.md). It answers to its own words and to the names of the
// scripts it took over: each of those is a file that names this program as its interpreter, so the first word is then its path.
#include "panels.hpp"
#include <array>

using namespace entropy;

namespace panels {
namespace {

struct Name {
    std::string_view word;
    int (*run)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"monitor-state", monitor_state}, {"hyprland-monitor-scaling", scaling}, {"hyprland-monitor-resolution", resolution}, {"hyprland-monitor-rotate", rotate},
    {"hyprland-monitor-layout", layout}, {"hyprland-monitor-persist", persist}, {"hyprland-monitor-internal", internal}, {"hyprland-monitor-internal-mirror", mirror},
    {"system-lid-open", lid_open}, {"system-lid-close", lid_close}, {"hw-laptop-closed", laptop_closed},
    {"powerprofiles-list", profiles_list}, {"powerprofiles-set", profiles_set}, {"powerprofiles-init", profiles_init}, {"battery-status", battery_status},
    {"audio-sink-availability", sink_availability}, {"audio-output-set-default", output_default}, {"audio-input-set-default", input_default}, {"audio-output-switch", output_switch},
    {"reminder", reminder}, {"menu-keybindings", keybindings}, {"font-list", font_list}, {"font-current", font_current},
    {"toggle-animations", animations}, {"toggle-input-device", input_device},
});

constexpr std::string_view help = R"(entropy-panels - what the panels for screens, power and sound ask and do

  entropy-panels WORD [WORDS...]      the same as entropy-WORD
  entropy-panels --list               every word there is
)";

int main_of(std::span<char *> arguments) {
    List words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-panels"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    // A link of the owner's may call a script by any name: the file that it leads to has ours.
    if (!a_script(called) && !words.empty() && words.front().contains('/') && is_link(words.front()))
        if (std::string to = real_path(words.front()); a_script(base_name(to))) words.front() = std::move(to);
    if (!a_script(called) && !words.empty() && a_script(base_name(words.front()))) {
        called = base_name(words.front());
        words.erase(words.begin());
    }
    if (a_script(called)) called.erase(0, family.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        if (!words.empty() && words.front() == "--help") called = "--help";     // a question is never the deed
    }
    if (called == "--help" || called == "-h" || called == "help") { print(help); return 0; }
    if (called == "--list") {
        for (const auto &name : names) print_line(name.word);
        return 0;
    }
    if (called == "reminder-fire") return reminder_fire(words);      // what a reminder's timer starts
    const auto at = std::ranges::find(names, called, &Name::word);
    if (at == names.end()) { note("entropy-panels: there is no \"" + called + "\"; entropy-panels --list says what there is"); return 2; }
    return at->run(words);
}

// PAM may start entropy-hw-laptop-closed with root's rights and the user's number. bash gave such rights up by itself.
bool own_rights() {
    const uid_t user = ::getuid();
    const gid_t group = ::getgid();
    return (::getegid() == group || !::setresgid(group, group, group)) && (::geteuid() == user || !::setresuid(user, user, user));
}

}
}

int main(int count, char **arguments) {
    if (!panels::own_rights()) return 1;
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);      // ignored by who started us, it would take away the exit codes of what we start
    try {
        const int code = panels::main_of(std::span(arguments, static_cast<std::size_t>(count)));
        return panels::heard ? code : 1;
    } catch (const std::exception &e) {
        panels::note("entropy-panels: " + std::string(e.what()));
        return 1;
    }
}
