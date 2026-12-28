// Author: etonedemid
// Colors, and a theme's palette with every name filled in that it leaves out.
#pragma once
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace theme {

struct Rgb {
    std::array<int, 3> part{};
    bool operator==(const Rgb &) const = default;
};

// "#rrggbb" and nothing else.
std::optional<Rgb> parse(std::string_view color);
bool is_color(std::string_view text);
std::string text(const Rgb &color);
std::string decimal(const Rgb &color, std::string_view between = ",");
// Rounded to the nearest, a half to the even one, and kept inside 0 to 255.
Rgb rounded(double r, double g, double b);
Rgb mix(const Rgb &a, const Rgb &b, double share);

double light(const Rgb &color);                     // as WCAG measures it
double contrast(const Rgb &a, const Rgb &b);
Rgb readable(const Rgb &color, const Rgb &ground, const Rgb &letters, double least = 3.0);

// key = value, sorted by key as entropy-theme-color prints it.
using Table = std::map<std::string, std::string, std::less<>>;
std::string_view look_up(const Table &table, std::string_view key);     // "" when it is not there

struct Palette {
    Table all;                                                  // every name, resolved
    std::vector<std::pair<std::string, std::string>> raw;       // what the file says, line by line
    std::vector<std::string> complaints;
    bool found = false;                                         // there is a file
    [[nodiscard]] std::string_view operator[](std::string_view key) const & { return look_up(all, key); }
    std::string_view operator[](std::string_view) && = delete;      // it looks into this object
    [[nodiscard]] std::optional<Rgb> color(std::string_view key) const { return parse((*this)[key]); }
};
Palette read_palette(const std::string &file);
Palette palette_of(std::string_view colors_toml, bool light_mode_file);

// The colors an app icon is drawn in, from the palette; none when it says too little.
Table icon_roles(const Palette &palette);
Table icon_roles(const Table &colors, bool told_raw);           // COLORS with what the file says under "raw_"

std::string terminal_sequences(const Palette &palette);         // what recolors a running terminal
std::string from_alacritty(std::string_view alacritty_toml);    // colors.toml made of an old theme's terminal colors, or ""

}
