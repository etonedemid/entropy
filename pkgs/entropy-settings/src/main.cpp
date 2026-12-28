// Author: etonedemid
// Entropy's program for settings (docs/settings.md). It answers to its own words and to the names of the scripts it took over:
// each of those is a file that names this program as its interpreter, so the first word is then the path of that file.
#include "common.hpp"
#include <csignal>

using namespace settings;

namespace {

struct Name {
    std::string_view word;
    int (*run)(Words);
    bool explains = false;      // it has a help of its own
    bool homeless = false;      // it writes nothing below HOME
};
constexpr auto names = std::to_array<Name>({
    {"bar", bar, true}, {"bar-text-color", bar_text_color, false, true}, {"dock", dock, true}, {"font-set", font_set, true}, {"display-text-size", text_size, true},
    {"hyprland-corners", corners}, {"hyprland-window-transparency", transparency}, {"hyprland-window-transparency-toggle", transparency_toggle, false, true},
    {"language", language}, {"weather-status", weather_status, false, true}, {"weather-location", weather_location}, {"weather-icon", weather_icon, false, true},
    {"notification-weather", notification_weather, false, true}, {"notification-time", notification_time, false, true}, {"notification-battery", notification_battery, false, true},
    {"battery-low", battery_low, false, true}, {"theme-switcher", theme_switcher}, {"theme-bg-switcher", background_switcher}, {"theme-remove", theme_remove},
    {"theme-bg-boot-intro", boot_intro}, {"input-method", input_method, false, true},
});

constexpr std::string_view help = R"(entropy-settings - the bar, the dock, fonts, language, weather and the pickers of themes

  entropy-settings WORD [WORDS...]    the same as entropy-WORD
  entropy-settings --list             every word there is

For example:
  entropy-settings bar position top
  entropy-settings display-text-size 14
  entropy-settings language list
)";

int main_of(std::span<char *> arguments) {
    std::vector<std::string> words;
    for (const char *argument : arguments) words.emplace_back(argument);
    static constexpr std::string_view family = "entropy-";
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with(family) && name != "entropy-settings"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string name(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    // A link of the owner's may call a script by any name: the file that it leads to has ours.
    if (!a_script(name) && !words.empty() && words.front().contains('/') && is_link(words.front()))
        if (std::string to = real_path(words.front()); a_script(base_name(to))) words.front() = std::move(to);
    if (!a_script(name) && !words.empty() && a_script(base_name(words.front()))) {
        name = base_name(words.front());
        words.erase(words.begin());
    }
    bool question = false;
    if (a_script(name)) name.erase(0, family.size());
    else {
        name = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        question = !words.empty() && (words.front() == "--help" || words.front() == "-h");
    }
    if (name == "-h" || name == "--help" || name == "help") return put(1, help) ? 0 : 1;
    if (name == "--list") {
        std::string out;
        for (const Name &n : names) (out += n.word) += '\n';
        return put(1, out) ? 0 : 1;
    }
    for (const Name &n : names)
        if (n.word == name) {
            if (question && !n.explains) return put(1, help) ? 0 : 1;     // never the deed
            called() = std::string(family) + name;
            if (home().empty() && !n.homeless) return fail_as("HOME is not set");
            return n.run(words);
        }
    complain("entropy-settings: no such word: " + name);
    return 2;
}

}

int main(int argc, char **argv) {
    // Started without one of these three, the next file we open would get its number, and what we say with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)Fd(open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    // Ignored by who started us, it would take away the exit codes of what we start.
    std::signal(SIGCHLD, SIG_DFL);
    // A reader that has gone is an error of the write, not the end of us.
    std::signal(SIGPIPE, [](int) {});     // caught, not ignored: the programs that we start have it as ever
    try {
        return main_of(std::span(argv, static_cast<std::size_t>(argc)));
    } catch (const std::exception &e) {
        return complain(std::string("entropy-settings: ") + e.what());
    }
}
