// Author: etonedemid
// The words of `entropy reverse` that this program does itself (entropy/reverse.py). Up to the first change each may still leave it all
// to Python, and does so with every doubt and every error that has nothing done behind it: one place knows those words.
#pragma once
#include "../command/options.hpp"
#include "compare.hpp"
#include "marks.hpp"
#include <ranges>

namespace command {

// The checkpoint called NAME: home:42, system:7, or a bare number when only one scope has it.
Point named(const std::string &name);
const std::string &only(const std::vector<std::string> &rest);

int mark(const Options &said, const std::vector<std::string> &rest);
int changes(const Options &said, const std::vector<std::string> &rest);
int back(const Options &said, const std::vector<std::string> &rest, bool folder);
int undo(const Options &said, const std::vector<std::string> &rest);
int pin(const std::vector<std::string> &rest, bool on);
int forget(const Options &said, const std::vector<std::string> &rest);
int prune(const Options &said, const std::vector<std::string> &rest);

// A name that changed, with the sign it gets.
struct Changed {
    std::string sign, path;
};
// Names under NEAR, a folder that holds everything listed below it only once.
void show(Say &say, std::vector<Changed> names, const std::string &near, std::size_t most = 40);
// The names of a Diff as whole paths under PATH.
std::string full_name(const std::string &path, const std::string &rel);

// Yes or no. An error: nobody can be asked, or he wants none of it.
Or<bool> confirmed(Say &say, const std::string &question, bool yes);
// Before anything is said: Python asks where there is no gum to do it.
void can_ask(const Say &say, bool yes);
int stopped_by_person(Say &say);

}
