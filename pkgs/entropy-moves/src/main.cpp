// Author: etonedemid
// Entropy's program for windows, workspaces and default programs (docs/moves.md). It answers to its own words and to the names of
// the scripts it took over: each of those is a file that names this program as its interpreter, so the first word is then its path.
#include "moves.hpp"
#include <entropy/text.hpp>

using namespace entropy;

namespace moves {
namespace {

// A command's name without "entropy-" is ours.
struct Name {
    std::string_view word;
    int (*run)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"hyprland-toggle", flag_toggle}, {"hyprland-toggle-enabled", flag_enabled}, {"hyprland-animations-off", animations_off},
    {"hyprland-window-gaps-toggle", window_gaps}, {"hyprland-window-single-square-aspect-toggle", window_square},
    {"hyprland-workspace-layout-current", layout_current}, {"hyprland-workspace-layout-default", layout_default}, {"hyprland-workspace-layout-toggle", layout_toggle},
    {"hyprland-software-rendering", software_rendering}, {"hyprland-session-lock-stranded", lock_stranded},
    {"restart-hyprctl", restart_hyprctl}, {"toggle-crash-capture", crash_capture},
    {"default-agent", default_agent}, {"default-dictation", default_dictation}, {"default-terminal", default_terminal}, {"default-editor", default_editor}, {"default-browser", default_browser},
    {"launch-screensaver", screensaver}, {"capture-webcam-list", webcam_list}, {"capture-webcam-resize", webcam_resize},
    {"system-sleep-lock", sleep_lock}, {"menu-tmux-keybindings", tmux_keys}, {"menu-herdr-keybindings", herdr_keys},
});

constexpr std::string_view help = R"(entropy-moves - windows, workspaces and default programs

  entropy-moves WORD [WORDS...]       the same as entropy-WORD
  entropy-moves --list                every word there is
)";

int main_of(std::span<char *> arguments) {
    List words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-moves"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    // A link of the person's may call a script by any name: the file that it leads to has ours.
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
        for (const auto &name : names) print_line(std::string(name.word));
        return 0;
    }
    const auto at = std::ranges::find(names, called, &Name::word);
    if (at == names.end()) { note("entropy-moves: there is no \"" + called + "\"; entropy-moves --list says what there is"); return 2; }
    try {
        return at->run(words);
    } catch (const std::exception &e) {
        note("entropy-moves: " + std::string(e.what()));
        // Whatever went wrong in here, the computer must not sleep unlocked: the script does it.
        if (at->run == sleep_lock) return become_script(called, words);
        return 1;
    }
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);
    const int code = moves::main_of(std::span(arguments, static_cast<std::size_t>(count)));
    return moves::heard ? code : 1;
}
