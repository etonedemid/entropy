// Author: etonedemid
#include "colors.hpp"
#include "places.hpp"
#include <algorithm>
#include <entropy/text.hpp>

using namespace entropy;

namespace theme {

std::optional<Rgb> parse(std::string_view color) {
    if (color.size() != 7 || color.front() != '#') return std::nullopt;
    Rgb out;
    for (std::size_t i = 0; i < 3; ++i) {
        int high = hex_digit(color.at(1 + 2 * i)), low = hex_digit(color.at(2 + 2 * i));
        if (high < 0 || low < 0) return std::nullopt;
        out.part.at(i) = high * 16 + low;
    }
    return out;
}
bool is_color(std::string_view text) { return parse(text).has_value(); }

std::string text(const Rgb &color) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out = "#";
    for (int v : color.part) {
        auto byte = static_cast<unsigned>(std::clamp(v, 0, 255));
        (out += digits.at(byte / 16)) += digits.at(byte % 16);
    }
    return out;
}
std::string decimal(const Rgb &color, std::string_view between) {
    return ((std::to_string(color.part[0]) += between) += std::to_string(color.part[1]) += between) += std::to_string(color.part[2]);
}
Rgb rounded(double r, double g, double b) {
    auto one = [](double v) { return static_cast<int>(std::clamp(std::nearbyint(v), 0.0, 255.0)); };
    return {{one(r), one(g), one(b)}};
}
Rgb mix(const Rgb &a, const Rgb &b, double share) {
    auto one = [&](std::size_t i) { return a.part.at(i) + (b.part.at(i) - a.part.at(i)) * share; };
    return rounded(one(0), one(1), one(2));
}

double light(const Rgb &color) {
    auto one = [&](std::size_t i) {
        double v = color.part.at(i) / 255.0;
        return v <= .03928 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4);
    };
    return .2126 * one(0) + .7152 * one(1) + .0722 * one(2);
}
double contrast(const Rgb &a, const Rgb &b) {
    auto [dark, bright] = std::minmax({light(a), light(b)});
    return (bright + .05) / (dark + .05);
}
// COLOR, moved toward LETTERS until it can be read on GROUND.
Rgb readable(const Rgb &color, const Rgb &ground, const Rgb &letters, double least) {
    for (int step = 0; step <= 10; ++step)
        if (Rgb now = mix(color, letters, step / 10.0); contrast(now, ground) >= least) return now;
    return letters;
}

std::string_view look_up(const Table &table, std::string_view key) {
    auto at = table.find(key);
    return at == table.end() ? std::string_view() : std::string_view(at->second);
}

// ---- entropy-theme-color, name for name: what is filled in, and from where, decides how every theme looks.
namespace {

// Whole numbers, in hundredths of a percent.
std::string shade(std::string_view from, std::string_view to, int share) {
    Rgb a = parse(from).value_or(Rgb{}), b = parse(to).value_or(Rgb{}), out;
    for (std::size_t i = 0; i < 3; ++i) out.part.at(i) = (a.part.at(i) * (10000 - share) + b.part.at(i) * share + 5000) / 10000;
    return text(out);
}

struct Names {
    std::string_view name, other;
};
constexpr std::array<Names, 8> short_names{{{"background", "bg"}, {"dark_background", "dark_bg"}, {"darker_background", "darker_bg"}, {"lighter_background", "lighter_bg"},
    {"foreground", "fg"}, {"dark_foreground", "dark_fg"}, {"light_foreground", "light_fg"}, {"bright_foreground", "bright_fg"}}};
constexpr std::array<Names, 14> hues{{{"red", "color1"}, {"green", "color2"}, {"yellow", "color3"}, {"blue", "color4"}, {"magenta", "color5"}, {"cyan", "color6"},
    {"bright_red", "color9"}, {"bright_green", "color10"}, {"bright_yellow", "color11"}, {"bright_blue", "color12"}, {"bright_magenta", "color13"}, {"bright_cyan", "color14"},
    {"magenta", "purple"}, {"bright_magenta", "bright_purple"}}};
constexpr std::array<Names, 17> numbered{{{"color0", "background"}, {"color1", "red"}, {"color2", "green"}, {"color3", "yellow"}, {"color4", "blue"}, {"color5", "magenta"},
    {"color6", "cyan"}, {"color7", "foreground"}, {"color8", "muted"}, {"color9", "bright_red"}, {"color10", "bright_green"}, {"color11", "bright_yellow"},
    {"color12", "bright_blue"}, {"color13", "bright_magenta"}, {"color14", "bright_cyan"}, {"color15", "bright_foreground"}, {"accent", "color4"}}};

void parse_lines(std::string_view file, Palette &out) {
    for (std::string_view line : lines(file)) {
        std::size_t split = line.find('=');
        std::string key;
        for (char c : line.substr(0, split))
            if (c != '"' && c != '\'' && c != ' ') key += c;
        if (key.empty() || key.starts_with('#')) continue;
        std::string_view value = split == std::string_view::npos ? std::string_view() : line.substr(split + 1);
        // Bash's read drops one = at the very end of a line when it is the only other one.
        if (value.ends_with('=') && value.find('=') == value.size() - 1) value.remove_suffix(1);
        if (std::size_t quote = value.find_first_of("\"'"); quote != std::string_view::npos) {
            value.remove_prefix(quote + 1);
            value = value.substr(0, value.find_first_of("\"'"));
        } else value = trim(value);
        if (!std::ranges::all_of(key, [](char c) { return is_word(c) || c == '-'; })) {
            out.complaints.emplace_back("entropy-theme-color: skipping key with unsupported characters");
            continue;
        }
        // The values end up in the files of many programs, so only what colors need is let through.
        if (!std::ranges::all_of(value, [](char c) { return is_word(c) || std::string_view("#(),.+/% -").contains(c); })) {
            out.complaints.push_back("entropy-theme-color: skipping " + key + ": unsupported characters in value");
            continue;
        }
        // Every value is written dozens of times: a long one would fill the disk.
        if (key.size() + value.size() > 1024) {
            out.complaints.emplace_back("entropy-theme-color: skipping a line that is longer than a color can be");
            continue;
        }
        out.raw.emplace_back(key, value);
        out.all.insert_or_assign(std::move(key), std::string(value));
    }
}

void resolve(Table &t, bool light_mode_file) {
    auto get = [&](std::string_view key) { return std::string(look_up(t, key)); };
    auto set = [&](std::string_view key, std::string value) { t.insert_or_assign(std::string(key), std::move(value)); };
    // KEY gets the first of OTHERS that says something, unless it says something itself. It is in the table afterwards, even if empty.
    auto fill = [&](std::string_view key, std::initializer_list<std::string_view> others) {
        if (!get(key).empty()) return;
        std::string value;
        for (std::string_view other : others)
            if (value.empty()) value = get(other);
        set(key, std::move(value));
    };
    auto shaded = [&](std::string_view key, std::string_view from, std::string_view to, int share) {
        if (get(key).empty()) set(key, shade(get(from), to, share));
    };

    for (auto [name, other] : short_names) fill(name, {other});
    fill("background", {"color0"});
    fill("foreground", {"color7"});
    if (!get("background").empty()) set("color0", get("background"));
    if (!get("foreground").empty()) set("color7", get("foreground"));
    for (auto [name, other] : hues) fill(name, {other});

    fill("light_foreground", {"color7", "foreground"});
    fill("bright_foreground", {"color15", "foreground"});
    set("cursor", get("bright_foreground"));
    fill("lighter_background", {"color0", "background"});
    fill("dark_foreground", {"color8", "foreground"});
    fill("muted", {"color8", "dark_foreground"});
    fill("selection", {"selection_background", "color8", "color0", "background"});
    fill("selection_background", {"selection"});
    fill("selection_foreground", {"bright_foreground"});
    fill("orange", {"yellow"});
    shaded("brown", "orange", "#000000", 5000);
    shaded("dark_background", "background", "#000000", 2500);
    shaded("darker_background", "background", "#000000", 5000);
    for (std::string_view hue : {"red", "yellow", "green", "cyan", "blue", "magenta"}) shaded("bright_" + std::string(hue), hue, "#ffffff", 2000);
    fill("purple", {"magenta"});
    fill("bright_purple", {"bright_magenta"});
    for (auto [name, other] : numbered) fill(name, {other});
    for (auto [name, other] : short_names)
        if (!get(name).empty()) set(other, get(name));

    fill("mode", {"theme_type"});
    if (get("mode").empty()) {
        auto ground = parse(get("background"));
        set("mode", light_mode_file || (ground && ground->part[0] + ground->part[1] + ground->part[2] > 382) ? "light" : "dark");
    }
    set("theme_type", get("mode"));
}

}

Palette palette_of(std::string_view colors_toml, bool light_mode_file) {
    Palette out;
    parse_lines(colors_toml, out);
    resolve(out.all, light_mode_file);
    return out;
}
Palette read_palette(const std::string &file) {
    auto said = read_file(file, text_limit);
    Palette out = palette_of(said.value_or(std::string()), is_file(std::string(folder_of(file)) + "/light.mode"));
    out.found = said.has_value();
    return out;
}

// ---- entropy-theme-osc
std::string terminal_sequences(const Palette &palette) {
    std::string out;
    auto put = [&](const std::string &code, std::string_view key) {
        if (std::string_view value = palette[key]; !value.empty()) ((((out += "\033]") += code) += ';') += value) += '\007';
    };
    put("10", "foreground");
    put("11", "background");
    put("12", "cursor");
    put("17", "selection_background");
    put("19", "selection_foreground");
    for (int i = 0; i < 16; ++i) put("4;" + std::to_string(i), "color" + std::to_string(i));
    return out;
}

// ---- entropy-theme-colors-from-alacritty
namespace {
// A color alone, with # or 0x and quotes as people write them, and a comment behind it: its six digits.
std::string alacritty_color(std::string_view value) {
    char quote = !value.empty() && (value.front() == '"' || value.front() == '\'') ? value.front() : '\0';
    if (quote) value.remove_prefix(1);
    if (value.starts_with("0x") || value.starts_with("0X")) value.remove_prefix(2);
    else if (quote && value.starts_with('#')) value.remove_prefix(1);
    std::string_view digits = value.substr(0, 6);
    if (digits.size() != 6 || !std::ranges::all_of(digits, [](char c) { return hex_digit(c) >= 0; })) return {};
    value.remove_prefix(6);
    bool closed = quote && !value.empty() && (value.front() == '"' || value.front() == '\'');
    if (closed) value.remove_prefix(1);
    // An opening quote alone is accepted, but then nothing may come behind the color.
    if (quote && !closed && !value.empty()) return {};
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
    if (!value.empty() && value.front() != '#') return {};
    return "#" + lower(digits);
}
}

std::string from_alacritty(std::string_view alacritty_toml) {
    auto blank = [](std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
        return s;
    };
    // [colors.normal] black = ... comes before [colors] normal.black = ..., and of two the first.
    Table direct, dotted;
    std::string section;
    for (std::string_view line : lines(alacritty_toml)) {
        std::string_view bare = blank(line);
        if (bare.starts_with('[')) {
            std::size_t end = bare.find(']');
            section = end != std::string_view::npos && end == bare.size() - 1 ? std::string(bare.substr(1, end - 1)) : std::string();
            continue;
        }
        std::size_t split = line.find('=');
        if (section.empty() || split == std::string_view::npos) continue;
        std::string_view key = blank(line.substr(0, split));
        std::string color = alacritty_color(blank(line.substr(split + 1)));
        if (key.empty() || key.starts_with('#') || color.empty()) continue;
        (section == "colors" && key.contains('.') ? dotted : direct).try_emplace((section + ".").append(key), color);
    }
    auto at = [&](std::string_view key) { return direct.contains(key) ? std::string(look_up(direct, key)) : std::string(look_up(dotted, key)); };
    constexpr std::array<std::string_view, 8> names{"black", "red", "green", "yellow", "blue", "magenta", "cyan", "white"};
    std::array<std::string, 16> color;
    for (std::size_t i = 0; i < 8; ++i) {
        color.at(i) = at("colors.normal." + std::string(names.at(i)));
        if (color.at(i).empty()) return {};
        color.at(i + 8) = at("colors.bright." + std::string(names.at(i)));
        if (color.at(i + 8).empty()) color.at(i + 8) = color.at(i);
    }
    if (auto ground = at("colors.primary.background"); !ground.empty()) color[0] = ground;
    if (auto letters = at("colors.primary.foreground"); !letters.empty()) color[7] = letters;
    auto selection = at("colors.selection.background");
    std::string out = "accent = \"" + color[4] + "\"\nselection = \"" + (selection.empty() ? color[7] : selection) + "\"\n\nbackground = \"" + color[0] + "\"\nforeground = \"" + color[7] + "\"\n\n";
    for (std::size_t i = 0; i < 16; ++i) out += "color" + std::to_string(i) + " = \"" + color.at(i) + "\"\n";
    return out;
}

}
