// Author: etonedemid
// Everything Entropy draws, in the colors of any theme (docs/look.md). The packaged files are in the colors of the "entropy"
// theme; each of those has a place in the palette, so a file for another theme is the same file with every color exchanged.
#pragma once
#include "colors.hpp"
#include <entropy/error.hpp>
#include <unordered_map>

namespace theme {

// Colors by name in an order that is kept, because the files are written in it.
using Named = std::vector<std::pair<std::string, Rgb>>;
Rgb named(const Named &colors, std::string_view name);

// What FOLDER's theme does not say: [hud] in its shell.toml for the panels, [Entropy] in qtengine.colors for Qt.
entropy::Result<> fill_in(const std::string &folder, const Palette &palette);

// GTK, icons, editors, mpv, lazygit and fastfetch in the colors of the theme in use: ~/.local/state/entropy/look, changed as a whole.
entropy::Result<> write_look();

// The first lines of Discord's theme and the colors its drawing library reads, where our look for it is set up.
entropy::Result<> write_discord();

class Exchange {
    Named to;
    std::unordered_map<unsigned, Rgb> seen;     // by the color as a number
    struct Mixed {
        Rgb looks, becomes;
        std::string_view a, b;
        int share;
    };
    std::vector<Mixed> mixed;                   // what two names make together, for a color that is no name's own
    [[nodiscard]] Rgb find(const Rgb &color) const;
public:
    Exchange(Named to, const Palette &palette);
    Rgb color(const Rgb &from);
    std::string hex(std::string_view text);     // #rrggbb
    std::string all(std::string_view text);     // and 255, 106, 96 - 38;2;255;106;96 - rgb(4 2 2 / 70%)
    [[nodiscard]] const Named &palette() const { return to; }
};
// Where Entropy is red all over, another theme has colors that mean something.
std::string css_meanings(std::string_view css, const Named &palette);

}
