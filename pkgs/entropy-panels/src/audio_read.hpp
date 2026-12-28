// Author: etonedemid
// What pactl lists of sinks and sources.
#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace panels {

// "NAME<tab>1" for each device of `pactl list sinks|sources` (C locale) that can be used: one without ports, or with a port that does
// not say "not available". FRONTED is a sink that a speaker tuning stands before: it counts as not there.
std::string availability(std::string_view listing, std::string_view header, std::string_view fronted);
// The numbers of the sink inputs that belong to a program, apart from EasyEffects' own.
std::vector<std::string> program_streams(std::string_view listing);
// The numbers of the source outputs that are no filter's own capture.
std::vector<std::string> capture_streams(std::string_view listing);

struct Sink {
    std::string node, name, description, volume;
};
// The sink after CURRENT among those that can be used, from `pactl -f json list sinks`. Empty names where there is none.
Sink next_sink(std::string_view json, std::string_view current, std::string_view fronted);

}
