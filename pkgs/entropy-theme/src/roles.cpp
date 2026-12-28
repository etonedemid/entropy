// Author: etonedemid
// The colors of the app icons (entropy-theme-icon-palette). The same name means different things in different themes: magenta is
// violet in one and pink in the next, bright_foreground is the lightest color of a dark theme and the darkest of a light one.
//   icon_main, icon_main_end        the accent, or blue when that is gray or too close to the paper; and the far end of its gradient
//   icon_mark                       handles, cursors, keys: the theme's violet, else its amber, else its most vivid other color, else gray
//   icon_paper _body _edge _ink _shadow _contrast    the neutral pieces, the right way round in light themes
//   icon_red, icon_orange           the theme's own, or drawn from the accent when it has none
// A theme may set any of them in its colors.toml.
#include "colors.hpp"
#include <algorithm>
#include <entropy/text.hpp>
#include <span>

using namespace entropy;

namespace theme {
namespace {

using Text = std::string;

struct Hls {
    double h = 0, l = 0, s = 0;
};
double channel(std::string_view color, std::size_t i) { return (hex_digit(color.at(1 + 2 * i)) * 16 + hex_digit(color.at(2 + 2 * i))) / 255.0; }

// As Python's colorsys does it, the hue in degrees.
Hls hls(std::string_view color) {
    double r = channel(color, 0), g = channel(color, 1), b = channel(color, 2);
    auto [least, most] = std::minmax({r, g, b});
    Hls out{0, (most + least) / 2, 0};
    if (most == least) return out;
    double d = most - least;
    out.s = out.l <= 0.5 ? d / (most + least) : d / (2 - most - least);
    out.h = most == r ? (g - b) / d : most == g ? 2 + (b - r) / d : 4 + (r - g) / d;
    out.h = out.h / 6 * 360;
    if (out.h < 0) out.h += 360;
    return out;
}
Text from_shares(double r, double g, double b) {
    auto one = [](double v) { return static_cast<int>(v * 255 + 0.5); };
    return text(Rgb{{one(r), one(g), one(b)}});
}
Text from_hls(double h, double l, double s) {
    h = std::fmod(h, 360) / 360;
    if (h < 0) h += 1;
    if (s == 0) return from_shares(l, l, l);
    double q = l < 0.5 ? l * (1 + s) : l + s - l * s, p = 2 * l - q;
    auto part = [&](double t) {
        if (t < 0) t += 1;
        if (t > 1) t -= 1;
        if (t < 1.0 / 6) return p + (q - p) * 6 * t;
        if (t < 1.0 / 2) return q;
        if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
        return p;
    };
    return from_shares(part(h + 1.0 / 3), part(h), part(h - 1.0 / 3));
}
double hue(std::string_view c) { return hls(c).h; }
double saturation(std::string_view c) { return hls(c).s; }
double lightness(std::string_view c) { return hls(c).l; }
double turn(std::string_view a, std::string_view b) {
    double d = std::abs(hue(a) - hue(b));
    return d > 180 ? 360 - d : d;
}
double distance(std::string_view a, std::string_view b) {
    double sum = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        double d = channel(a, i) - channel(b, i);
        sum += d * d;
    }
    return std::sqrt(sum);
}
Text between(std::string_view a, std::string_view b, double p) {
    auto one = [&](std::size_t i) { return channel(a, i) * (1 - p) + channel(b, i) * p; };
    return from_shares(one(0), one(1), one(2));
}

// A color as a palette may write it, read as #rrggbb; anything else as it is.
Text plain(std::string_view c) {
    auto hex = [](std::string_view s) { return std::ranges::all_of(s, [](char x) { return hex_digit(x) >= 0; }); };
    if (c.size() == 9 && c.front() == '#' && hex(c.substr(1))) return Text(c.substr(0, 7));
    if (c.size() == 10 && c.starts_with("0x") && hex(c.substr(2))) return "#" + Text(c.substr(4));
    std::size_t open = c.find('(');
    if (open == std::string_view::npos || !c.ends_with(')')) return Text(c);
    if (Text name = lower(c.substr(0, open)); name != "rgb" && name != "rgba") return Text(c);
    std::string_view inside = c.substr(open + 1, c.size() - open - 2);
    if ((inside.size() == 6 || inside.size() == 8) && hex(inside)) return "#" + Text(inside.substr(0, 6));
    Rgb out;
    std::size_t parts = 0;
    for (std::string_view rest = inside;; ++parts) {
        std::size_t comma = rest.find(',');
        std::string_view one = rest.substr(0, comma);
        while (one.starts_with(' ')) one.remove_prefix(1);
        while (one.ends_with(' ')) one.remove_suffix(1);
        bool share = parts == 3;    // the fourth is how opaque it is
        if (one.empty() || parts > 3 || !std::ranges::all_of(one, [&](char x) { return is_digit(x) || (share && x == '.'); })) return Text(c);
        if (!share) out.part.at(parts) = std::min(number<int>(one).value_or(255), 255);
        if (comma == std::string_view::npos) break;
        rest.remove_prefix(comma + 1);
    }
    return parts < 2 ? Text(c) : text(out);
}

constexpr std::array<std::string_view, 13> hue_names{"red", "orange", "yellow", "green", "cyan", "blue", "magenta",
    "bright_red", "bright_yellow", "bright_green", "bright_cyan", "bright_blue", "bright_magenta"};
constexpr std::array<std::string_view, 11> role_names{"icon_main", "icon_main_end", "icon_mark", "icon_paper", "icon_body", "icon_edge", "icon_ink",
    "icon_shadow", "icon_contrast", "icon_red", "icon_orange"};

}

Table icon_roles(const Table &colors, bool told_raw) {
    Table color;
    for (const auto &[key, value] : colors) color.emplace(key, key == "mode" ? value : plain(value));
    auto get = [&](std::string_view key) { return Text(look_up(color, key)); };
    Text ground = get("background"), letters = get("foreground"), accent = get("accent");
    if (!is_color(ground) || !is_color(letters) || !is_color(accent)) return {};
    // Half a palette would draw broken icons: with one role the theme sets to something else there are none.
    for (std::string_view role : role_names)
        if (color.contains(role) && !is_color(get(role))) return {};
    auto own = [&](std::string_view role, Text &value) { if (color.contains(role)) value = get(role); };
    // The theme's own color where it stands apart from what it sits on.
    auto distinct = [](const Text &c, const Text &from, double apart, Text otherwise) { return is_color(c) && distance(c, from) > apart ? c : std::move(otherwise); };
    bool bright = get("mode") == "light";

    Text paper, body, shadow, contrast;
    if (bright) {
        paper = ground;
        body = distinct(get("lighter_background"), ground, 0.02, between(ground, letters, 0.06));
        shadow = between(distinct(get("dark_background"), ground, 0.02, between(ground, letters, 0.1)), letters, 0.35);
        contrast = letters;
    } else {
        paper = distinct(get("bright_foreground"), ground, 0.3, letters);
        body = ground;
        shadow = get("darker_background");
        if (!is_color(shadow) || lightness(shadow) > lightness(ground) + 0.05) shadow = between(ground, "#000000", 0.5);
    }
    own("icon_paper", paper);
    own("icon_body", body);
    own("icon_shadow", shadow);
    if (!bright) contrast = shadow;

    Text edge = get("muted"), ink = get("dark_foreground");
    if (!is_color(edge) || distance(edge, body) <= 0.08 || distance(edge, paper) <= 0.15 || distance(edge, letters) <= 0.05) edge = between(body, letters, 0.25);
    if (!is_color(ink) || distance(ink, paper) <= 0.15) ink = between(paper, body, 0.55);

    Text main = accent;
    if ((saturation(main) < 0.2 || distance(main, paper) <= 0.25) && is_color(get("blue"))) main = get("blue");
    own("icon_main", main);

    // Whether the palette names no hue of its own, as a theme that sets only its accent, background and foreground. Told from
    // what the file says where that is known, so that a gray theme which names its grays keeps them.
    auto bare = [&] {
        if (told_raw) {
            for (std::string_view name : hue_names) if (color.contains("raw_" + Text(name))) return false;
            for (int i = 1; i <= 14; ++i) if (i != 7 && i != 8 && color.contains("raw_color" + std::to_string(i))) return false;
            return true;
        }
        if (Text red = get("red"); is_color(red) && distance(red, letters) > 0.05) return false;
        return std::ranges::none_of(hue_names, [&](std::string_view name) { Text c = get(name); return is_color(c) && saturation(c) >= 0.2 && distance(c, accent) > 0.05; });
    };
    // The first of NAMES in a range of hues that stands apart from the main color.
    auto pick = [&](std::initializer_list<std::string_view> names, double low, double high) -> Text {
        for (std::string_view name : names)
            if (Text c = get(name); is_color(c) && saturation(c) >= 0.12 && hue(c) >= low && hue(c) <= high && turn(c, main) >= 25) return c;
        return {};
    };
    Text mark = pick({"bright_magenta", "magenta"}, 245, 290);
    if (mark.empty()) mark = pick({"yellow", "bright_yellow", "green", "orange"}, 30, 55);
    if (mark.empty())
        for (std::string_view name : hue_names)
            if (Text c = get(name); is_color(c) && saturation(c) >= 0.35 && turn(c, main) >= 40 && lightness(c) >= 0.3 && lightness(c) <= 0.85 && (mark.empty() || saturation(c) > saturation(mark))) mark = c;
    if (mark.empty() && bare() && saturation(main) >= 0.2) mark = from_hls(hue(main) + 40, lightness(main), saturation(main));
    if (mark.empty()) mark = between(letters, edge, 0.5);

    // The theme's own red and orange, whatever their hue, unless it has none; then one as strong as the accent.
    auto warm = [&](std::string_view name, double degrees) {
        Text c = get(name);
        if (is_color(c) && !(bare() && saturation(c) < 0.2)) return c;
        return from_hls(degrees, std::clamp(lightness(main), 0.5, 0.65), std::max(saturation(main), 0.55));
    };
    Table role{{"icon_main", main}, {"icon_main_end", between(main, paper, 0.3)}, {"icon_mark", mark}, {"icon_paper", paper}, {"icon_body", body}, {"icon_edge", edge},
        {"icon_ink", ink}, {"icon_shadow", shadow}, {"icon_contrast", contrast}, {"icon_red", warm("red", 355)}, {"icon_orange", warm("orange", 25)}};
    for (auto &[name, value] : role) own(name, value);
    return role;
}

Table icon_roles(const Palette &palette) {
    Table colors = palette.all;
    for (const auto &[key, value] : palette.raw) colors.insert_or_assign("raw_" + key, value);
    return icon_roles(colors, !palette.raw.empty());
}

}
