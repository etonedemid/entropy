// Author: etonedemid
// Brightness: what the files and programs say, and how a step is counted.
#pragma once
#include "json.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace keys {

// "+5%", "5%-" or "50%". Nothing for what only brightnessctl reads, and for a zero in front, which Bash counts in eights.
struct Step {
    char way = '=';     // '+', '-', or '=' for this very value
    long percent = 0;
};
std::optional<Step> step_of(std::string_view text);

// As brightnessctl counts, in floats and rounded: which level is so many percent, and back.
long level_of(long percent, long most);
long percent_of(long level, long most);
long level_after(const Step &step, long level, long most);

// The monitors as Hyprland tells them.
struct Monitor {
    std::string name;
    bool focused = false, apple = false, off = false, lit = false;
};
std::optional<std::vector<Monitor>> monitors_in(std::string_view text);

// The platform package's displays.conf: its lines of at most three words.
struct Displays {
    std::vector<std::string> skipped, preferred;
    bool only_with_ddc = false;
};
Displays displays_in(std::string_view text);

// ddcutil's answers: on which bus this monitor is, and its brightness.
std::optional<long> bus_in(std::string_view detected, std::string_view monitor);
struct Range {
    long now = 0, most = 0;
};
std::optional<Range> range_in(std::string_view answer);

}
