// Author: etonedemid
// The words this program answers itself. Each returns the exit status, or leaves it all to Python before anything is said.
#pragma once
#include "options.hpp"
#include "status.hpp"
#include <ranges>

namespace command {

int tell_boot(Screen &screen, bool json);
int tell_kit(Screen &screen, bool json);
int tell_login(Screen &screen, bool json);
int tell_points(Screen &screen, bool json);
// Making checkpoints, going back and clearing up, in src/reverse.
int tell_reverse(const Options &said);
// All the checks, the slow ones too, in src/reverse as well.
int tell_doctor(Screen &screen, bool json);
int help(Screen &screen);
int help_of(Screen &screen, std::string_view usage);
// A word that is none of our commands: a script of the desktop, and the few that are known by another name.
int desktop(Screen &screen, std::vector<std::string> words);
// What a script of the desktop says about itself.
struct Known {
    std::string file, group, name, route, summary, arguments;
    std::vector<std::string> aliases, examples;     // each with "entropy" in front
    bool root = false, hidden = false;
};
std::vector<Known> known_scripts();
bool is_program(const std::string &path);
// `entropy commands [--all] [--json]`
int tell_scripts(Screen &screen, const std::vector<std::string> &words);
// What can come next, for the shells: WORDS are those before the one being typed.
int complete(Screen &screen, const std::vector<std::string> &words);

struct Offer {
    std::string word, text;
};
std::vector<Offer> kit_names();
// TITLES of entropy/boot.py: what `entropy boot` calls the systems it knows, in the order it looks for them.
inline constexpr std::array<Row, 7> boot_names{{{"entropy", "Entropy"}, {"lts", "Entropy with the long-term kernel"}, {"rewind", "Entropy from an earlier checkpoint"},
    {"windows", "Windows"}, {"fortnite", "CachyOS set up for Easy Anti-Cheat"}, {"cachyos", "CachyOS"}, {"firmware", "the firmware's own settings"}}};
std::vector<std::string> names_after(const std::vector<std::string> &words);

}
