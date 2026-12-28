// Author: etonedemid
// What is said to Hyprland, and the switches it reads when it starts.
#include "moves.hpp"
#include "parse.hpp"
#include <thread>

using namespace entropy;

namespace moves {
namespace {

int reload() {
    // Without the session's name (ssh, a unit) hyprctl finds the running one.
    if (hyprland_folder().empty()) (void)quiet({"hyprctl", "--instance", "0", "reload"});
    else (void)hypr("/reload", seconds(10));
    return 0;       // no Hyprland to reload is no failure: it reads the saved settings when it starts
}

int window_flag(std::string_view name, const std::string &flag, const std::string &ask, Words words) {
    const auto done = [&] {
        if (flag == "window-no-gaps") print_line(hypr_switched(flag) ? "off" : "on");     // as the script answered
        return 0;
    };
    // The Lua that does the keys does this too: at once, with no reload. Where it cannot be asked, the script does it.
    if (hyprland_folder().empty()) return said({"hyprctl", "--instance", "0", "eval", ask}).text == "ok" ? done() : become_script(name, words);
    auto sent = hyprland_send("/eval " + ask, seconds(5));
    if (!sent) return become_script(name, {});
    const auto answer = listen_to(*sent, Deadline(seconds(5)));
    // Sent and not answered: it may have run, and running the script too would switch back.
    if (!answer) { note("entropy-" + std::string(name) + ": Hyprland does not answer"); return 1; }
    return trim(*answer) == "ok" ? done() : become_script(name, {});
}

// What entropy-windows says, for the two questions that the menu and the dock ask all the time.
bool is_layout(std::string_view word) { return word == "floating" || word == "dwindle" || word == "scrolling"; }

std::optional<int> no_desktop() {
    if (took(hypr("/version"))) return std::nullopt;
    note("entropy-windows: no desktop is running here");
    return 1;
}
int print_layout(const std::string &workspace) {
    const std::string file = text_of(or_else("XDG_STATE_HOME", in_home(".local/state")) + "/entropy/layouts", text_limit);
    auto found = layouts_of(file, workspace);
    if (found.empty()) found = layouts_of(file, "default");
    if (found.empty()) found = {"floating"};
    for (const auto &line : found) print_line(line);
    return 0;
}
int set_layout(const std::string &lua) {
    const auto answer = hypr("/eval " + lua);
    if (answer && answer->starts_with("ok")) return 0;
    std::string text = answer.value_or("");
    while (text.ends_with('\n')) text.pop_back();
    note("entropy-windows: Hyprland said: " + text);
    return 1;
}

// The script's usage lines.
int flag_usage() {
    note("Usage: entropy-hyprland-toggle <flag-name> [on|off|toggle]");
    return 1;
}

}

int flag_toggle(Words words) {
    if (words.empty()) return flag_usage();
    const std::string &name = words[0], action = words.size() < 2 || words[1].empty() ? "toggle" : words[1];
    const std::string file = state("toggles/hypr/" + name + ".lua"), source = desktop_folder() + "/default/hypr/toggles/" + name + ".lua";
    const auto off = [&] {
        if (::unlink(file.c_str()) && errno != ENOENT && errno != ENOTDIR) note("cannot remove " + file + ": " + std::generic_category().message(errno));
    };
    const auto on = [&] {
        if (!is_file(source)) { note("Flag not found: " + name); return false; }
        const auto text = read_file(source, text_limit);
        if (!text) note(text.error().text);
        return text && put(file, *text);
    };
    if (action == "on") {
        if (!on()) return 1;
    } else if (action == "off") off();
    else if (action == "toggle") {
        if (is_file(file)) { off(); print_line("off"); }
        else {
            if (!on()) return 1;
            print_line("on");
        }
    } else return flag_usage();
    return restart_hyprctl({});
}

int flag_enabled(Words words) { return hypr_switched(words.empty() ? std::string_view() : std::string_view(words.front())) ? 0 : 1; }

int animations_off(Words) {
    if (hypr_switched("no-animations")) return 0;
    const std::string mark = environment("XDG_RUNTIME_DIR") + "/hypr/" + environment("HYPRLAND_INSTANCE_SIGNATURE") + "/entropy-software-rendering";
    if (!exists(mark) || switched("animations-without-gpu")) return 1;
    return option_bool(hypr("j/getoption animations:enabled").value_or("")) == "true" ? 1 : 0;
}

int window_gaps(Words words) { return window_flag("hyprland-window-gaps-toggle", "window-no-gaps", "entropy.actions.toggle('window-no-gaps')", words); }
int window_square(Words words) { return window_flag("hyprland-window-single-square-aspect-toggle", "single-window-aspect-ratio", "entropy.actions.square()", words); }

// The three names that the menu and the dock ask by. Anything else they are given goes to entropy-windows, which says what it takes.
int layout_current(Words words) {
    const std::string word = words.empty() ? "" : words.front();
    if ((!word.empty() && !is_digit(word.front())) || hyprland_folder().empty()) return become(with({"entropy-windows", "layout"}, words));
    // A word with more than digits is no number of a workspace: the script's sed would read it as a pattern.
    if (!std::ranges::all_of(word, is_digit)) return become(with({"entropy-windows", "layout"}, words));
    if (auto code = no_desktop()) return *code;
    return print_layout(word.empty() ? workspace_in(hypr("/activeworkspace").value_or("")) : word);
}
int layout_default(Words words) {
    const std::string word = words.empty() ? "" : words.front();
    if ((!word.empty() && !is_layout(word)) || hyprland_folder().empty()) return become(with({"entropy-windows", "layout", "default"}, words));
    if (auto code = no_desktop()) return *code;
    return word.empty() ? print_layout("default") : set_layout("entropy.windows.default_layout(\"" + word + "\")");
}
int layout_toggle(Words words) {
    const std::string word = words.empty() || words.front().empty() ? "next" : words.front();
    if ((word != "next" && word != "back" && !is_layout(word)) || hyprland_folder().empty()) return become({"entropy-windows", "layout", word});
    if (auto code = no_desktop()) return *code;
    return set_layout("entropy.windows.layout(\"" + word + "\")");
}

int restart_hyprctl(Words words) {
    // Updates ask not to reload a Hyprland whose program was replaced on disk.
    if (environment("ENTROPY_RELOAD_SKIP_REPLACED") == "1") {
        if (environment("HYPRLAND_INSTANCE_SIGNATURE").empty()) return become_script("restart-hyprctl", words);
        const std::string lock = text_of(hyprland_folder() + "/hyprland.lock", 4096);
        const auto pid = number<unsigned>(first_line(lock));
        if (pid && link_text(or_else("ENTROPY_RESTART_HYPRCTL_PROC_ROOT", "/proc") + "/" + std::to_string(*pid) + "/exe").ends_with(" (deleted)")) return 0;
    }
    return reload();
}

// Once, when the desktop starts: a session that draws on the processor gets no animations, blur and shadows.
int software_rendering(Words) {
    const std::string runtime = environment("XDG_RUNTIME_DIR"), session = environment("HYPRLAND_INSTANCE_SIGNATURE");
    if (runtime.empty() || session.empty()) return 0;
    const std::string mark = runtime + "/hypr/" + session + "/entropy-software-rendering";
    if (exists(mark)) return 0;
    const auto log = [](const std::string &text, bool debug) {
        (void)quiet(debug ? List{"logger", "-t", "entropy", "-p", "user.debug", text} : List{"logger", "-t", "entropy", text});
    };
    // Hyprland starts this before it has settled on its card: it is asked for up to ten seconds.
    Said probe;
    int attempts = 0;
    for (; attempts < 20; ++attempts) {
        auto answer = run({.words = {"entropy-hw-software-rendering", "--print"}, .time = seconds(10), .answer = true});
        probe = answer ? Said{answer->code, std::move(answer->text)} : Said{2, {}};
        while (probe.text.ends_with('\n')) probe.text.pop_back();
        if (probe.code != 2) break;
        std::this_thread::sleep_for(milliseconds(500));
    }
    const std::string &renderer = probe.text;
    if (probe.code == 2) log("Couldn't read Hyprland's GL renderer after " + std::to_string(attempts) + " tries, so its animations stay as configured.", true);
    if (probe.code != 0) return 0;
    if (auto done = write_file(mark, renderer + "\n"); !done) note(done.error().text);
    if (switched("animations-without-gpu")) {
        log("Hyprland renders on the CPU (" + renderer + "); animations stay on, as Appearance turned them back on.", false);
        return 0;
    }
    (void)hypr("/reload", seconds(10));
    // Whatever is still on after the reload is what ~/.config/hypr turned back on.
    std::string kept;
    bool unread = false;
    for (const auto &[option, name] : {std::pair{"animations:enabled", "animations"}, {"decoration:blur:enabled", "blur"}, {"decoration:shadow:enabled", "shadows"}}) {
        const std::string is = option_bool(hypr(std::string("j/getoption ") + option).value_or(""));
        if (is == "true") (kept += kept.empty() ? "" : " and ") += name;
        else if (is != "false") unread = true;
    }
    if (unread) log("Hyprland renders on the CPU (" + renderer + "), but its animations, blur or shadows setting couldn't be read after the reload.", true);
    else if (!kept.empty()) log("Hyprland renders on the CPU (" + renderer + "); keeping the " + kept + " ~/.config/hypr turns on.", false);
    else {
        log("Hyprland renders on the CPU (" + renderer + "), so animations, blur and shadows are off for this session.", false);
        // The notice comes once on a machine, and not where animations were off by choice already.
        const std::string noticed = state("software-rendering-noticed");
        if (exists(noticed) || hypr_switched("no-animations")) return 0;
        if (quiet({"entropy-notification-wait", "15"}) == 0) {
            (void)quiet({"entropy-notification-send", "--app-name", "Software Rendering", "-g", "\U000F061A", "-u", "normal", "-t", "30000",
                         phrase("animations.softwareRendering"), phrase("animations.softwareRenderingBody")});
            Result<> done = make_folders(std::string(folder_of(noticed)));
            if (done) done = write_file(noticed, "");
            if (!done) note(done.error().text);
        } else log("No notification server after 15s, so the software-rendering notice went unshown.", true);
    }
    return 0;
}

// True when the session holds a lock that no other locker is alive to own. 0 stranded, 1 unlocked, 2 undetermined.
int lock_stranded(Words words) {
    if (const int code = pass({"entropy-hyprland-session-locked"})) return code;
    const std::string own = words.empty() ? "" : words.front();
    const auto folder = open_folder("/proc");
    const auto all = folder ? entries(*folder) : std::unexpected(folder.error());
    if (!all) { note(all.error().text); return 2; }     // who cannot look does not take somebody's lock away
    for (const auto &entry : *all) {
        if (entry.name == own || !std::ranges::all_of(entry.name, is_digit)) continue;
        const std::string process = "/proc/" + entry.name;
        const auto is = status(process);
        if (!is || is->st_uid != ::geteuid()) continue;
        const std::string comm = text_of(process + "/comm", 64);
        if (const auto name = first_line(comm); name == "quickshell" || name == "qs" || name == "hyprlock") return 2;
    }
    return 0;
}

int crash_capture(Words words) {
    constexpr std::string_view usage = "Usage: entropy-toggle-crash-capture";
    if (words.size() == 1 && (words.front() == "-h" || words.front() == "--help")) { print_line(std::string(usage)); return 0; }
    if (!words.empty()) { note(usage); return 1; }
    (void)pass({"entropy-toggle", "crash-capture-off"});
    const bool off = pass({"entropy-toggle-enabled", "crash-capture-off"}) == 0;
    return notify("\U000F16A1", phrase(off ? "crash.captureDisabled" : "crash.captureEnabled"));
}

}
