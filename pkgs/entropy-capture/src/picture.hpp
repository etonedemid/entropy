// Author: etonedemid
// A part of what the screens showed, upright, eight bits a color, and as a PNG.
#pragma once
#include "screens.hpp"

namespace capture {

struct Color {
    std::uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Color &) const = default;
};
Color pixel(const Shot &shot, int x, int y);        // of the upright picture; it must be in there

// "#ff6a60", of 0x..RRGGBB.
std::string hex_of(std::uint32_t color);

// Gives its rows one at a time, to several threads at once. It looks into the shots it was made of.
struct Picture {
    int width = 0, height = 0;
    std::function<void(int y, std::span<Color> row)> row;
};
// PART in pixels of this one screen, cut to it.
Picture part_of(const Screen &screen, Box part);
// PLACE in the desktop's units, over all screens, as fine as the finest of them. Where no screen is it stays black.
Picture part_of(const std::list<Screen> &screens, const Box &place);

// Empty when there is no memory for it.
std::string png(const Picture &picture);

// The same picture in memory that can be shown, for a format that cannot.
entropy::Result<Shot> plain(const Shot &shot);

}
