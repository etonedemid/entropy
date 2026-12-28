// Author: etonedemid
// Entropy's small commands (docs/keys.md): what a key, a panel or a menu row starts. main.cpp says which name runs which of these.
#pragma once
#include <entropy/owned.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace keys {

using Words = std::span<const std::string>;

// -- shell.cpp: calls into the running shell
int shell(Words);
int osd(Words);
int dismiss_notice(Words);
int menu(Words);
int switch_media_source(Words);
// `entropy-shell -q WORDS`: waits for the shell, and nobody hears how it went. HELD is let go once the request is out: who comes next
// sends behind us, and need not wait while the shell draws.
void tell_shell(const std::vector<std::string> &words, entropy::Fd *held = nullptr);
// The same for a caller who need not wait: the shell may be drawing and answer some frames later.
void tell_shell_behind(const std::vector<std::string> &words);
struct Shown {
    std::string icon{}, message{}, progress{}, duration{}, audio_sink{};
};
void show(const Shown &, entropy::Fd *held = nullptr);

// -- words.cpp: the person's language
int translate(Words);
std::string phrase(const std::string &key, const std::vector<std::string> &arguments = {});
// A plain number with that language's point and digits; anything else as it is.
std::string local_number(const std::string &value);

// -- notice.cpp
int notice(Words);

// -- flags.cpp: a file that is there or not
int toggle(Words);
int toggle_enabled(Words);
int toggle_bar(Words);
int toggle_idle(Words);
int toggle_silence(Words);
int toggle_screensaver(Words);

// -- night.cpp
int toggle_night(Words);
int night_runs(Words);
int restart_night(Words);

// -- there.cpp: is it installed
int packages_present(Words);
int packages_missing(Words);
int commands_present(Words);
int commands_missing(Words);
// Where Bash's `command -v` finds NAME, its own words included; "" when nowhere.
std::string found(const std::string &name);

// -- chosen.cpp: the default programs
int default_terminal(Words);
int default_browser(Words);
int default_browser_entry(Words);
int default_editor(Words);

// -- terminal.cpp
int terminal_folder(Words);
int launch_terminal(Words);
int launch_tui(Words);

int hook(Words);

// -- light.cpp
int display_device(Words);
int display_brightness(Words);
int monitor_brightness(Words);
int keyboard_brightness(Words);
int microphone_light(Words);

// -- sound.cpp
int output_sink(Words);
int output_volume(Words);
int input_mute(Words);

}
