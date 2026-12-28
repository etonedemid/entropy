// Author: etonedemid
// Programs that run, and the settings of those that do not: each hears of a new theme in its own way.
#pragma once
#include "colors.hpp"
#include <entropy/error.hpp>
#include <initializer_list>
#include <sys/types.h>
#include <thread>
#include <vector>

namespace theme {

// One look at every process, for all who ask.
class Running {
    std::vector<std::pair<pid_t, std::string>> all;
public:
    Running();
    [[nodiscard]] std::vector<pid_t> named(std::string_view name) const;
    // Only to those that wait for it: a signal nobody handles ends a program.
    void signal(std::string_view name, int number) const;
};

// Text into terminals of ours, each time the whole of it. One whose program prints without a pause is waited for beside the rest,
// and one that was stopped (Ctrl+S) only for a moment. The last wait ends with this object.
class Terminals {
    std::vector<std::jthread> late;
public:
    void write(const std::string &tty, const std::string &text);
};

// -- what is on the screen
void color_foot(const Running &running, const Palette &palette, Terminals &terminals);
void color_tmux(const Running &running, const Palette &palette, Terminals &terminals);
void reload_terminals(const Running &running);

// -- what is read at the next start, or watched. ACTIVATE: the program is told to use our theme from now on.
entropy::Result<> set_gnome(const Palette &palette);
entropy::Result<> set_qt();
entropy::Result<> set_claude(bool activate);
entropy::Result<> set_pi(bool activate);
entropy::Result<> set_fcitx5(bool activate, const Running &running);

// The scripts that still do their own work: whether NAME (without entropy-theme-set-) would find any here.
bool has_work(std::string_view name, const Palette &palette);

}
