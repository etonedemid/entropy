// Author: etonedemid
// Entropy's program for keys (docs/keys.md). It answers to its own words and to the names of the scripts it took over: each of those is
// a file that names this program as its interpreter, so the first word is then the path of that file.
#include "keys.hpp"
#include "places.hpp"
#include <csignal>

using namespace entropy;

namespace keys {
namespace {

// A command's name without "entropy-" is ours.
struct Name {
    std::string_view word;
    int (*run)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"shell", shell}, {"osd", osd}, {"menu", menu}, {"notification-send", notice}, {"notification-dismiss", dismiss_notice}, {"i18n", translate},
    {"toggle", toggle}, {"toggle-enabled", toggle_enabled}, {"toggle-bar", toggle_bar}, {"toggle-idle", toggle_idle},
    {"toggle-notification-silencing", toggle_silence}, {"toggle-screensaver", toggle_screensaver},
    {"toggle-nightlight", toggle_night}, {"runs-hyprsunset", night_runs}, {"restart-hyprsunset", restart_night},
    {"pkg-present", packages_present}, {"pkg-missing", packages_missing}, {"cmd-present", commands_present}, {"cmd-missing", commands_missing},
    {"default-terminal", default_terminal}, {"default-browser", default_browser}, {"default-editor", default_editor}, {"cmd-default-browser", default_browser_entry},
    {"cmd-terminal-cwd", terminal_folder}, {"launch-terminal", launch_terminal}, {"launch-tui", launch_tui}, {"hook", hook},
    {"hw-display", display_device}, {"brightness-display", display_brightness}, {"brightness-display-ddc", monitor_brightness},
    {"brightness-keyboard", keyboard_brightness}, {"brightness-keyboard-mute", microphone_light},
    {"audio-output-sink", output_sink}, {"audio-output-volume", output_volume}, {"audio-input-mute", input_mute}, {"audio-source-switch", switch_media_source},
});

constexpr std::string_view help = R"(entropy-keys - what the keys, the panels and the menu start

  entropy-keys WORD [WORDS...]        the same as entropy-WORD
  entropy-keys --list                 every word there is

For example:
  entropy-keys audio-output-volume raise
  entropy-keys brightness-display +5%
  entropy-keys shell shell ping
)";

int main_of(std::span<char *> arguments) {
    std::vector<std::string> words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-keys"; };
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
        for (const auto &name : names) print_line(std::string(name.word));
        return 0;
    }
    auto at = std::ranges::find(names, called, &Name::word);
    if (at == names.end()) { note("entropy-keys: there is no \"" + called + "\"; entropy-keys --list says what there is"); return 2; }
    return at->run(words);
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);      // ignored by who started us, it would take away the exit codes of what we start
    try {
        int code = keys::main_of(std::span(arguments, static_cast<std::size_t>(count)));
        return keys::heard ? code : 1;
    } catch (const std::exception &e) {
        keys::note("entropy-keys: " + std::string(e.what()));
        return 1;
    }
}
