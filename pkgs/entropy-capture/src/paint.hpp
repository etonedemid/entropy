// Author: etonedemid
// What lies over the standing picture: the dark, the frame around what is marked, its size and its name. All of it in whole pixels of
// one screen. Only what changed is painted again: a screen has eight million pixels.
#pragma once
#include "box.hpp"
#include "letters.hpp"
#include <cstdint>
#include <entropy/text.hpp>
#include <span>

namespace capture {

// Colors as they lie in memory: the letters' are solid, the dark lets the picture through.
struct Look {
    std::uint32_t box = 0xff040202, text = 0xffff6a60, pale = 0xffffe8e0, dim = 0xffa83c3a, hot = 0xffe01414, on_hot = 0xff040202, dark = 0;
};
Look look();                // the theme's

class Canvas {
    std::span<std::uint32_t> pixels;
    int width, height;
public:
    Canvas(std::span<std::uint32_t> on, int w, int h) : pixels(on.first(static_cast<std::size_t>(w) * static_cast<std::size_t>(h))), width(w), height(h) {}
    [[nodiscard]] Box all() const { return {0, 0, width, height}; }
    void fill(const Box &where, std::uint32_t color) {
        const Box b = where.within(all());
        for (int y = b.y; y < b.bottom(); ++y)
            std::ranges::fill(pixels.subspan(static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(b.x), static_cast<std::size_t>(b.w)), color);
    }
    void letters(std::string_view text, int x, int y, int zoom, std::uint32_t color) {
        for (const char c : text) {
            const auto rows = letter_rows[c > ' ' && c <= '~' ? static_cast<std::size_t>(c - ' ') : 0];
            for (int row = 0; row < letter_height; ++row) {
                unsigned bits = 0;
                for (const char digit : rows.substr(static_cast<std::size_t>(row) * 3, 3)) bits = bits << 4U | static_cast<unsigned>(entropy::hex_digit(digit));
                for (int column = 0; column < letter_width; ++column)
                    if (bits >> (letter_width - 1 - column) & 1U) fill({x + column * zoom, y + row * zoom, zoom, zoom}, color);
            }
            x += letter_width * zoom;
        }
    }
};

// A name of a program may be anything: what we have no letter for is a question mark, and it ends somewhere.
std::string plain_letters(std::string_view text, std::size_t most);

struct Sign {               // a small box with letters
    Box place;
    std::string text;
    bool hot = false;
    bool operator==(const Sign &) const = default;
};
// What one screen shows. ZOOM is how many pixels a thin line has.
struct Scene {
    bool dark = true;
    int zoom = 1;
    Box inner, outer;       // what is marked, and with its frame
    std::vector<Sign> signs;
    bool operator==(const Scene &) const = default;
};
Scene scene(int width, int height, int zoom, const Box &marked, const std::string &size, const std::string &name);

// Where NOW looks another way than BEFORE did. ALL: when there was nothing.
void differences(const std::optional<Scene> &before, const Scene &now, const Box &all, std::vector<Box> &out);
// Makes NOW out of BEFORE, or of nothing. WORK is room for it.
void paint(Canvas &canvas, const Look &look, const std::optional<Scene> &before, const Scene &now, std::vector<Box> &work);

}
