// Author: etonedemid
// Windows by what they are called: bring one to the front, or start its program, and close them all.
#include "pass.hpp"
#include "pattern.hpp"
#include "program.hpp"
#include "start.hpp"
#include "windows.hpp"
#include <entropy/shell.hpp>

using namespace entropy;

namespace start {
namespace {

// ALOUD: what Hyprland says to the second way is printed, and hyprctl's code for a refusal is ours, as in the script.
int to_front(const std::string &address, bool aloud) {
    if (dispatch("hl.dsp.focus({ window = \"address:" + address + "\" })")) return 0;
    std::string said;
    (void)dispatch("focuswindow address:" + address, &said);      // Hyprland without Lua
    if (aloud) print_line(said);
    return said.starts_with("error:") ? 7 : 0;
}

// A command that a key or menu wrote as one text. Plain words and quotes need no shell; for all else it is the caller's Bash.
std::optional<List> plain_words(std::string_view text) {
    List out;
    std::string word;
    bool inside = false;
    for (std::size_t at = 0; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '\'' || c == '"') {
            const std::size_t end = text.find(c, at + 1);
            if (end == std::string_view::npos) return std::nullopt;
            const std::string_view quoted = text.substr(at + 1, end - at - 1);
            if (c == '"' && quoted.find_first_of("$`\\!") != std::string_view::npos) return std::nullopt;
            word += quoted;
            inside = true, at = end;
        } else if (c == ' ' || c == '\t') {
            if (inside) out.push_back(std::exchange(word, {}));
            inside = false;
        } else if (is_word(c) || std::string_view("-./:@%+,=").contains(c)) word += c, inside = true;
        else return std::nullopt;
    }
    if (inside) out.push_back(std::move(word));
    // A word like A=b would have been a setting for the shell, and "exec" is one of its own.
    if (out.empty() || out.front().contains('=')) return std::nullopt;
    return out;
}

constexpr std::string_view usage = "Usage: entropy-launch-or-focus [window-pattern] [launch-command|-- command [args...]]";
constexpr std::string_view tui_usage = "Usage: entropy-launch-or-focus-tui [--app-id=<app-id>] <command> [args...]";

}

int become_apart(List words) {
    if (::getpgrp() == ::getpid()) {
        pid_t child = ::fork();
        if (child > 0) return 0;
        if (child < 0) note("cannot fork: " + std::generic_category().message(errno));
    }
    (void)::setsid();
    return become(std::move(words));
}

int focus(const std::string &wish) {
    auto pattern = Pattern::of(wish);
    auto found = windows();
    if (found.all.empty()) return 1;
    std::ranges::stable_sort(found.all, {}, &Window::focused);
    auto fits = [&](const std::string &text) { return pattern ? pattern->in(text) : std::nullopt; };
    const Window *first = nullptr;
    for (const auto &window : found.all) {
        auto yes = fits(window.name);
        if (!yes) return pass_script("hyprland-focus-app", List{wish});
        if (*yes) { first = &window; break; }
    }
    // An agent's terminal has the class of all of them, and its own name in the title that it had first.
    if (!first)
        for (const auto &window : found.all) {
            if (window.first_name != "org.entropy.agent") continue;
            auto yes = fits(window.first_title);
            if (!yes) return pass_script("hyprland-focus-app", List{wish});
            if (*yes) { first = &window; break; }
        }
    return first ? to_front(first->address, false) : 1;
}

int focus_app(Words words) {
    if (words.empty() || words.front().empty()) { note("Usage: entropy-hyprland-focus-app <app-name>"); return 1; }
    return focus(words.front());
}

int launch_or_focus(Words words) {
    if (words.empty()) { print_line(std::string(usage)); return 1; }
    const std::string &wish = words.front();
    const auto pattern = Pattern::of("\\b" + wish + "\\b");
    for (const auto &window : windows().all) {
        for (const std::string *text : {&window.name, &window.title}) {
            auto yes = pattern ? pattern->in(*text) : std::nullopt;
            if (!yes) return become_script("launch-or-focus", words);
            if (*yes) return to_front(window.address, true);
        }
    }
    if (words.size() == 1) return become_apart({"uwsm-app", "--", wish});
    if (words[1] == "--") {
        if (words.size() == 2) { note(usage); return 1; }
        return become_apart(List(words.begin() + 2, words.end()));
    }
    if (auto plain = plain_words(words[1])) return become_apart(std::move(*plain));
    return become({"bash", "-c", "eval exec setsid \"$1\"", "entropy-launch-or-focus", words[1]});
}

int launch_or_focus_tui(Words words) {
    std::string id;
    List call{"entropy-launch-tui"};
    if (!words.empty() && words.front().starts_with("--app-id=")) {
        id = words.front().substr(9);
        call.push_back(words.front());
        words = words.subspan(1);
    }
    if (words.empty()) { note(tui_usage); return 1; }
    // As `basename`.
    auto last_part = [](std::string_view path) {
        while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
        return std::string(path == "/" ? path : base_name(path));
    };
    const std::string &first = words.front();
    // One text with spaces is a whole command, as Hyprland's helpers and older menus of the owner's give it.
    if (words.size() == 1 && first.find_first_of(" \t\n\v\f\r") != std::string::npos && ::access(first.c_str(), X_OK)) {
        const auto parts = entropy::words(first);
        if (id.empty()) id = "org.entropy." + last_part(parts.empty() ? std::string_view(first) : parts.front());
        std::string line = call.front() + " ";
        if (call.size() > 1) {
            std::string quoted = call[1];
            replace_all(quoted, "'", "'\\''");
            line += "'" + quoted + "' ";
        }
        return launch_or_focus(List{id, line + first});
    }
    if (id.empty()) id = "org.entropy." + last_part(first);
    List all{id, "--"};
    all.insert(all.end(), call.begin(), call.end());
    all.insert(all.end(), words.begin(), words.end());
    return launch_or_focus(all);
}

int close_windows(Words words) {
    auto open = windows();
    if (open.answer != Windows::Answer::there) return 1;
    // A window that is gone does not mean that its program has written down everything.
    std::vector<Program> programs;
    const bool wait = !words.empty() && words.front() == "--wait";
    std::string all;
    for (const auto &window : open.all) {
        if (wait && window.process > 1 && std::ranges::none_of(programs, [&](const Program &p) { return p.number() == window.process; }))
            if (auto owner = status("/proc/" + std::to_string(window.process)); owner && owner->st_uid == ::geteuid()) programs.emplace_back(static_cast<pid_t>(window.process), false);
        all += (all.empty() ? "" : " ; ") + ("dispatch hl.dsp.window.close({ window = \"address:" + window.address) + "\" })";
    }
    if (!all.empty()) (void)hyprland_ask("[[BATCH]]" + all, ms(2000));
    // The programs may begin to save before anybody waits for the shell.
    const Fd answer = Shell().send({"shell", "hideAll"});
    if (!dispatch("o.workspaces.focus(1)")) (void)dispatch("workspace 1");
    if (answer) (void)listen_to(answer, Deadline(ms(300)), '\x1e');
    (void)all_ended(programs, Deadline(std::chrono::hours(1)));
    return 0;
}

}
