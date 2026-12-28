// Author: etonedemid
// Entropy's program for the panels of screens, power and sound (docs/panels.md). main.cpp says which name runs which of these.
#pragma once
#include <csignal>
#include <entropy/files.hpp>
#include <entropy/hypr.hpp>
#include <entropy/run.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace panels {

using Words = std::span<const std::string>;
using List = std::vector<std::string>;

inline std::string env_or(const char *name, std::string_view otherwise) {
    std::string value = entropy::environment(name, 1U << 16U);
    return value.empty() ? std::string(otherwise) : value;
}
inline const std::string &home() {
    static const std::string path = entropy::environment("HOME");
    return path;
}
inline std::string in_home(std::string_view path) { return (home() + "/").append(path); }
inline std::string runtime_folder() { return env_or("XDG_RUNTIME_DIR", "/tmp"); }
inline std::string state_home() { return env_or("XDG_STATE_HOME", in_home(".local/state")); }
inline std::string desktop_folder() { return entropy::environment("ENTROPY_PATH"); }

inline constexpr std::size_t text_limit = 4U << 20U;
inline constexpr std::string_view monitor_glyph = "\U000F0379", reminder_glyph = "\U000F088C", animation_glyph = "\U000F05D8";

inline bool heard = true;       // everything we printed found its way out
inline void note(std::string_view text) { (void)entropy::write_all(2, std::string(text) + "\n", "a note"); }
inline void print(std::string_view text) { heard = entropy::write_all(1, text, "the answer").has_value() && heard; }
inline void print_line(std::string_view text) { print(std::string(text) + "\n"); }
inline bool all_digits(std::string_view text) { return !text.empty() && std::ranges::all_of(text, entropy::is_digit); }

// -- other programs

// Runs with our input, output and errors, as a line of a script does. Its exit code.
inline int pass(List words, std::chrono::milliseconds time = std::chrono::hours(24)) {
    entropy::detail::Plan plan;
    sigset_t usual;
    ::sigemptyset(&usual);
    ::sigaddset(&usual, SIGPIPE);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setflags(&plan.how, POSIX_SPAWN_SETSIGDEF);
    auto argv = entropy::detail::pointers(words);
    pid_t pid = -1;
    if (int code = ::posix_spawnp(&pid, argv.front(), &plan.files, &plan.how, argv.data(), ::environ)) {
        note("cannot start " + words.front() + ": " + std::generic_category().message(code));
        return code == ENOENT ? 127 : 126;
    }
    entropy::Child child(pid, false);
    auto code = child.wait(entropy::Deadline(time));
    if (!code) { note(words.front() + " " + code.error().text); return 124; }
    return *code;
}
// Its errors go nowhere, as `2>/dev/null`; what it prints and how it ended. Nothing when it cannot run or takes too long.
inline std::optional<entropy::Answer> ask(List words, std::chrono::milliseconds time = std::chrono::seconds(10), std::string input = {}, List around = {}) {
    auto answer = entropy::run({.words = std::move(words), .time = time, .input = std::move(input), .environment = std::move(around), .answer = true, .limit = text_limit});
    if (!answer) return std::nullopt;
    return std::move(*answer);
}
// Only what it does counts, as `>/dev/null 2>&1`. What it leaves running is not waited for. Its exit code; nothing as above.
inline std::optional<int> quiet(List words, std::chrono::milliseconds time = std::chrono::seconds(10)) {
    auto done = entropy::run({.words = std::move(words), .time = time});
    if (!done) return std::nullopt;
    return done->code;
}
// As "$(PROGRAM)": what it prints without the line ends behind, whatever its code.
inline std::string said(List words, std::chrono::milliseconds time = std::chrono::seconds(10)) {
    auto answer = ask(std::move(words), time);
    if (!answer) return {};
    while (answer->text.ends_with('\n')) answer->text.pop_back();
    return std::move(answer->text);
}
inline std::string phrase(const std::string &key, const List &arguments = {}) {
    List words{"entropy-i18n", key};
    words.insert(words.end(), arguments.begin(), arguments.end());
    return said(std::move(words));
}
inline int notify(std::string_view glyph, const std::string &headline, const std::string &body = {}) {
    List words{"entropy-notification-send", "-g", std::string(glyph), headline};
    if (!body.empty()) words.push_back(body);
    return pass(words);
}
// `entropy-hyprland-toggle FLAG off` and entropy-restart-hyprctl.
inline void reload_hyprland() {
    // In an update the script looks first whether Hyprland's own file was replaced under it.
    if (entropy::environment("ENTROPY_RELOAD_SKIP_REPLACED") == "1") (void)quiet({"entropy-restart-hyprctl"});
    // Outside the session (ssh) there is no signature: hyprctl finds the Hyprland that runs.
    else if (entropy::environment("HYPRLAND_INSTANCE_SIGNATURE").empty()) (void)quiet({"hyprctl", "--instance", "0", "reload"});
    else (void)entropy::hyprland_ask("/reload", std::chrono::seconds(10));
}
inline std::string toggle_file(std::string_view flag) { return (in_home(".local/state/entropy/toggles/hypr/") + std::string(flag)) + ".lua"; }

// -- screens.cpp
int monitor_state(Words);
int scaling(Words);
int resolution(Words);
int rotate(Words);
int layout(Words);
int persist(Words);
int internal(Words);
int mirror(Words);
// -- lid.cpp
int lid_open(Words);
int lid_close(Words);
int laptop_closed(Words);
// -- power.cpp
int profiles_list(Words);
int profiles_set(Words);
int profiles_init(Words);
int battery_status(Words);
// -- audio.cpp
int sink_availability(Words);
int output_default(Words);
int input_default(Words);
int output_switch(Words);
// -- reminder.cpp
int reminder(Words);
int reminder_fire(Words);
// -- binds.cpp
int keybindings(Words);
// -- look.cpp
int font_list(Words);
int font_current(Words);
int animations(Words);
int input_device(Words);

}
