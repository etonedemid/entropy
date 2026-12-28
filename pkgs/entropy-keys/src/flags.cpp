// Author: etonedemid
// Switches that are a file: there or not. The shell and Hyprland's settings watch the same files.
#include "keys.hpp"
#include "pass.hpp"

using namespace entropy;

namespace keys {
namespace {

using List = std::vector<std::string>;

std::string flag(std::string_view name) { return state("toggles/").append(name); }

// As `touch`: a file that is there gets the time of now.
bool set(const std::string &file, bool there) {
    if (!there) {
        if (!::unlink(file.c_str()) || errno == ENOENT || errno == ENOTDIR) return true;
        note("cannot remove " + file + ": " + std::generic_category().message(errno));
        return false;
    }
    if (auto made = make_folders(std::string(folder_of(file))); !made) { note(made.error().text); return false; }
    Fd fd(open_raw(AT_FDCWD, file, O_WRONLY | O_CREAT | O_NOCTTY | O_NONBLOCK));
    if ((fd ? ::futimens(fd.get(), nullptr) : ::utimensat(AT_FDCWD, file.c_str(), nullptr, 0)) == 0) return true;
    note("cannot write " + file + ": " + std::generic_category().message(errno));
    return false;
}

int toggled(const std::string &name, const std::string &how) {
    // A name of no file: what `touch` makes of it is its own affair.
    if (name.empty() || name.ends_with('/')) return pass_script("toggle", List{name, how});
    const std::string file = flag(name);
    if (how == "on" || how == "off") return set(file, how == "on") ? 0 : 1;
    if (how == "toggle" || how.empty()) return set(file, !is_file(file)) ? 0 : 1;
    note("Usage: entropy-toggle <flag-name> [toggle|on|off]");
    return 1;
}

// For those that take no words but one: its answer, or nothing to go on.
std::optional<int> alone(Words words, const std::string &name) {
    if (words.empty()) return std::nullopt;
    bool help = words.size() == 1 && (words.front() == "-h" || words.front() == "--help");
    if (help) print_line("Usage: " + name);
    else note("Usage: " + name);
    return help ? 0 : 1;
}

}

int toggle(Words words) {
    if (words.empty()) { note("Usage: entropy-toggle <flag-name> [toggle|on|off]"); return 1; }
    return toggled(words[0], words.size() < 2 ? std::string() : words[1]);
}

int toggle_enabled(Words words) { return !words.empty() && is_file(flag(words.front())) ? 0 : 1; }

int toggle_bar(Words words) {
    (void)toggled("bar-off", words.empty() ? std::string() : words.front());
    // The shell watches the folder and can miss changes that come quickly, so it is told as well. Its answer says nothing, and while it
    // draws the bar of the last press it comes only after two or three frames.
    tell_shell_behind({"entropy.bar", "syncHidden"});
    return 0;
}

int toggle_idle(Words words) {
    const std::string file = state("indicators/stay-awake"), wish = words.empty() || words.front().empty() ? "toggle" : words.front();
    if (wish == "status" || wish == "--status") {
        print(is_file(file) ? "{\"enabled\":true,\"class\":\"enabled\",\"tooltip\":\"Allow Idle Lock & Screensaver\"}\n"
                            : "{\"enabled\":false,\"class\":\"disabled\",\"tooltip\":\"Stay Awake\"}\n");
        return 0;
    }
    bool awake = wish == "stay-awake" || wish == "awake" || wish == "on", idle = wish == "allow-idle" || wish == "idle" || wish == "off";
    if (!awake && !idle && wish != "toggle") { note("Usage: entropy-toggle-idle [toggle|stay-awake|allow-idle|status]"); return 1; }
    (void)set(file, awake || (!idle && !is_file(file)));
    print(is_file(file) ? "disabled\n" : "enabled\n");
    return 0;
}

int toggle_silence(Words words) {
    if (auto code = alone(words, "entropy-toggle-notification-silencing")) return *code;
    tell_shell({"notifications", "toggleDnd"});
    tell_shell({"entropy.indicators", "refresh"});
    return 0;
}

int toggle_screensaver(Words words) {
    if (auto code = alone(words, "entropy-toggle-screensaver")) return *code;
    const std::string file = flag("screensaver-off");
    (void)set(file, !is_file(file));
    return notice(List{"-g", "\U000F1104", phrase(is_file(file) ? "screensaver.disabled" : "screensaver.enabled")});
}

}
