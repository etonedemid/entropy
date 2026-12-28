// Author: etonedemid
// The windows that Hyprland has. An answer that does not come is not the same as no windows.
#pragma once
#include "places.hpp"
#include <chrono>
#include <entropy/hypr.hpp>
#include <entropy/json.hpp>

namespace start {

struct Window {
    std::string address, name, title, first_name, first_title;      // NAME is its class
    long process = 0, focused = 0;                                  // FOCUSED: 0 was in front last
    bool mapped = false;
};
struct Windows {
    enum class Answer : unsigned char { there, gone, silent };      // GONE: there is no Hyprland
    Answer answer = Answer::gone;
    std::vector<Window> all;
};
// JSON of Hyprland's. A window's title is whatever its program sent, and an older X11 program sends no UTF-8: such bytes become a sign
// that stands for them, or one title would make all the rest unreadable.
std::optional<Json> json_of(std::string_view text);
std::string sound(std::string_view text);           // TEXT with that sign for what is no UTF-8, and without zero bytes

// What `hyprctl clients -j` says. Nothing for what is no such list, or has something in it that is no window.
std::optional<std::vector<Window>> windows_in(std::string_view text);
Windows windows(std::chrono::milliseconds time = std::chrono::milliseconds(2000));

// Which Hyprland is meant: the one that our surroundings name, if it lives. Who calls from ssh knows none, and a terminal that outlived a
// crash of Hyprland knows the one from before: then the newest that lives. False when there is none.
bool find_hyprland();

// CALL of Hyprland's Lua ("hl.dsp...") or a dispatcher of the older kind; true when it said "ok".
bool dispatch(const std::string &call, std::string *said = nullptr);

}
