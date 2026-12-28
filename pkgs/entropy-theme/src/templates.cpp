// Author: etonedemid
#include "templates.hpp"
#include "follow.hpp"
#include "places.hpp"
#include <algorithm>
#include <entropy/text.hpp>

using namespace entropy;

namespace theme {
namespace {

// "0.3", "30%", "30": a share from 0 to 1.
std::optional<double> share_of(std::string_view amount) {
    bool hundred = amount.ends_with('%');
    if (hundred) amount.remove_suffix(1);
    std::size_t dot = amount.find('.');
    auto digits = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, is_digit); };
    if (!digits(amount.substr(0, dot)) || (dot != std::string_view::npos && !digits(amount.substr(dot + 1)))) return std::nullopt;
    double value = number<double>(amount).value_or(1);
    if (hundred || value > 1) value /= 100;
    return std::clamp(value, 0.0, 1.0);
}

bool is_angle(std::string_view word) {
    if (!word.ends_with("deg")) return false;
    word.remove_suffix(3);
    if (word.starts_with('-')) word.remove_prefix(1);
    std::size_t dot = word.find('.');
    auto digits = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, is_digit); };
    return digits(word.substr(0, dot)) && (dot == std::string_view::npos || digits(word.substr(dot + 1)));
}

// A color for the shell, which reads #rrggbb: from Hyprland's rgb(rrggbb), rgba(rrggbbaa) and 0xaarrggbb, and rgb(1,2,3).
std::string shell_color(std::string color) {
    auto hex = [](std::string_view s) { return std::ranges::all_of(s, [](char c) { return hex_digit(c) >= 0; }); };
    if ((color.size() == 7 || color.size() == 9) && color.front() == '#' && hex(std::string_view(color).substr(1))) return color.substr(0, 7);
    if (color.size() == 10 && color.starts_with("0x") && hex(std::string_view(color).substr(2))) return "#" + color.substr(4);
    std::size_t open = color.find('(');
    if (open == std::string::npos || !color.ends_with(')')) return color;
    if (std::string name = lower(std::string_view(color).substr(0, open)); name != "rgb" && name != "rgba") return color;
    std::string_view inside = std::string_view(color).substr(open + 1, color.size() - open - 2);
    if ((inside.size() == 6 || inside.size() == 8) && hex(inside)) return "#" + std::string(inside.substr(0, 6));
    Rgb out;
    for (std::size_t i = 0;; ++i) {
        std::size_t comma = inside.find(',');
        std::string_view one = inside.substr(0, comma);
        if (one.empty() || i > 3 || !std::ranges::all_of(one, [&](char c) { return is_digit(c) || (i == 3 && c == '.'); })) return color;
        if (i < 3) out.part.at(i) = std::min(number<int>(one).value_or(255), 255);
        if (comma == std::string_view::npos) return i < 2 ? color : text(out);
        inside.remove_prefix(comma + 1);
    }
}

}

Templates::Templates(Table from) : colors(std::move(from)) {
    values.reserve(colors.size() * 3);
    for (const auto &[key, value] : colors) {
        values.insert_or_assign("{{ " + key + " }}", value);
        values.insert_or_assign("{{ " + key + "_strip }}", value.starts_with('#') ? value.substr(1) : value);
        if (auto color = parse(value)) values.insert_or_assign("{{ " + key + "_rgb }}", decimal(*color));
    }
}

std::optional<std::string> Templates::made(std::string_view token) const {
    std::string_view inside = token.substr(2, token.size() - 4);
    auto said = words(inside);
    if (said.size() < 2 || inside.contains('}')) return std::nullopt;
    std::string_view what = said.front();

    if (what == "mix" || what == "mix_strip" || what == "mix_rgb") {
        if (said.size() != 4 || said[1].contains('-') || said[2].contains('-')) return std::nullopt;
        auto a = parse(look_up(colors, said[1])), b = parse(look_up(colors, said[2]));
        auto share = share_of(said[3]);
        if (!a || !b || !share) return std::nullopt;
        Rgb out;
        // Rounded half up, and in this order, as awk did it: another way round moves some colors by one.
        for (std::size_t i = 0; i < 3; ++i) out.part.at(i) = static_cast<int>(a->part.at(i) * (1 - *share) + b->part.at(i) * *share + 0.5);
        return what == "mix" ? text(out) : what == "mix_strip" ? text(out).substr(1) : decimal(out);
    }
    if (what != "hypr_gradient" && what != "gradient_start" && what != "shell_gradient") return std::nullopt;

    // A name of the palette, else what comes behind it (a name again, or as it stands), else itself.
    std::string_view rest = trim(inside);
    for (int i = 0; i < 2; ++i) {
        while (!rest.empty() && !is_space(rest.front())) rest.remove_prefix(1);
        rest = trim_left(rest);
    }
    std::string otherwise(rest);
    std::string spec(look_up(colors, said[1]));
    if (spec.empty()) spec = look_up(colors, otherwise);
    if (spec.empty()) spec = otherwise.empty() ? std::string(said[1]) : otherwise;

    auto named = [&](std::string_view word) {
        std::string_view value = look_up(colors, word);
        return std::string(value.empty() ? word : value);
    };
    std::vector<std::string> stops;
    std::string angle;
    for (std::string_view word : words(spec)) {
        if (is_angle(word)) angle = word.substr(0, word.size() - 3);
        else stops.push_back(named(word));
    }
    if (what == "gradient_start") return shell_color(named(trim(stops.empty() ? spec : stops.front())));
    if (what == "shell_gradient") {
        if (stops.empty()) return spec;
        std::string out;
        for (const auto &stop : stops) (out += out.empty() ? "" : " ") += stop;
        return angle.empty() ? out : out + " " + angle + "deg";
    }
    if (stops.size() < 2) return "\"" + (stops.empty() ? spec : stops.front()) + "\"";
    std::string out = "{ colors = {";
    for (std::size_t i = 0; i < stops.size(); ++i) ((out += i ? ", \"" : " \"") += stops[i]) += '"';
    out += " }";
    return (angle.empty() ? out : out + ", angle = " + angle) + " }";
}

std::string Templates::render(std::string_view text) const {
    std::string out;
    out.reserve(text.size() + text.size() / 8);
    // A token is on one line and no longer than this. Without an end to the search, a file full of braces would take hours.
    constexpr std::size_t longest = 1024;
    while (!text.empty()) {
        std::size_t line = std::min(text.find('\n'), text.size() - 1) + 1;
        for (std::string_view rest = text.substr(0, line); !rest.empty();) {
            std::size_t open = rest.find("{{");
            out += rest.substr(0, open);
            if (open == std::string_view::npos) break;
            rest.remove_prefix(open);
            std::size_t close = rest.substr(0, longest).find("}}", 2);
            std::string_view token = close == std::string_view::npos ? std::string_view() : rest.substr(0, close + 2);
            if (auto at = values.find(token); at != values.end()) out += at->second;
            else if (auto value = token.empty() ? std::nullopt : made(token)) out += *value;
            else { out += '{'; rest.remove_prefix(1); continue; }
            rest.remove_prefix(token.size());
        }
        text.remove_prefix(line);
    }
    return out;
}

// ---- sections of shell.toml
namespace {
// The name in "  [name]  # comment", or nothing.
std::string_view heading(std::string_view line) {
    line = trim_left(line);
    std::size_t end = line.find(']');
    if (!line.starts_with('[') || end == std::string_view::npos || end < 2) return {};
    std::string_view behind = trim_left(line.substr(end + 1));
    return behind.empty() || behind.starts_with('#') ? line.substr(1, end - 1) : std::string_view();
}
}

std::string with_section(std::string_view shell_toml, std::string_view name, std::string_view section) {
    std::string body = "[" + std::string(name) + "]\n", out;
    for (std::string_view line : lines(section))
        if (heading(line) != name) (body += line) += '\n';
    bool inside = false, done = false;
    auto put = [&] {
        if (!done) out += body;
        done = true;
    };
    auto all = lines(shell_toml);
    for (std::string_view line : all) {
        if (std::string_view found = heading(line); !found.empty()) {
            if (inside) put();
            inside = found == name;
            if (inside) continue;
        }
        if (!inside) (out += line) += '\n';
    }
    if (inside || !done) {
        if (!all.empty()) out += '\n';
        put();
    }
    return out;
}

// ---- glass (entropy-theme-set-glass)
namespace {
struct Marks {
    std::string_view open, close;   // of a comment in this kind of file
    [[nodiscard]] std::string line(std::string_view what) const { return ((std::string(open) + " entropy-glass ").append(what)).append(close); }
};
constexpr std::string_view newline_added = "begin after a line without a newline";

// Without the block, and without the line end that was added for it: the file as it was before.
std::string without_block(const std::string &text, const Marks &marks) {
    std::string begin = std::string(marks.open) + " entropy-glass begin", end = marks.line("end"), out;
    if (!text.contains(begin)) return text;
    bool inside = false, added = false;
    for (std::string_view line : lines(text)) {
        added = added || line == marks.line(newline_added);
        if (!inside && line.starts_with(begin)) inside = true;
        else if (inside) inside = line != end;
        else (out += line) += '\n';
    }
    if (!text.ends_with('\n') && out.ends_with('\n') && !inside && !lines(text).back().starts_with(end)) out.pop_back();
    if (added && out.ends_with('\n')) out.pop_back();
    return out;
}
std::string with_block(std::string text, const Marks &marks, std::string_view block) {
    bool open_end = !text.empty() && !text.ends_with('\n');
    if (open_end) text += '\n';
    return ((((text += marks.line(open_end ? newline_added : "begin")) += '\n') += block) += '\n') += marks.line("end") + "\n";
}
bool glassy() { return is_file(xdg("XDG_STATE_HOME", ".local/state") + "/entropy/toggles/hypr/window-glassy.lua"); }

// Changes FILE where CHANGE makes something else of it. Through a link: these may be somebody's dotfiles.
template <class Change> Result<> rewrite(const std::string &file, Change change) {
    auto old = read_file(file);
    if (!old) return {};
    std::string now = change(*old);
    return now == *old ? Result<>() : write_file(is_link(file) ? real_path(file) : file, now);
}
}

Result<> set_glass(const std::string &folder) {
    constexpr Marks hash{"#", ""};
    bool on = glassy();
    Result<> all;
    auto also = [&](Result<> one) { if (!one && all) all = std::move(one); };
    also(rewrite(folder + "/foot.ini", [&](const std::string &old) {
        std::string text = without_block(old, hash);
        auto all_lines = lines(text);
        if (!on || std::ranges::any_of(all_lines, [](std::string_view l) { l = trim_left(l); return l.starts_with("blur") && trim_left(l.substr(4)).starts_with('='); })) return text;
        // foot blurs only when its own file asks for it. TOML and foot refuse a section said twice, so it goes into the one there is.
        std::string out;
        bool put = false;
        for (std::string_view line : all_lines) {
            (out += line) += '\n';
            std::string_view behind = line.starts_with("[colors-dark]") ? trim_left(line.substr(13)) : std::string_view("no");
            if (put || !(behind.empty() || behind.starts_with('#'))) continue;
            out += "# entropy-glass begin\nblur=yes\n# entropy-glass end\n";
            put = true;
        }
        if (!put) return with_block(std::move(text), hash, "[colors-dark]\nblur=yes");
        if (!text.ends_with('\n') && !out.ends_with("# entropy-glass end\n")) out.pop_back();
        return out;
    }));
    also(rewrite(folder + "/ghostty.conf", [&](const std::string &old) {
        std::string text = without_block(old, hash);
        return on ? with_block(std::move(text), hash, "gtk-custom-css = " + desktop_folder() + "/default/gtk/glass.css") : text;
    }));
    // These had a see-through ground of their own once.
    for (const char *name : {"/alacritty.toml", "/kitty.conf", "/btop.theme"}) also(rewrite(folder + name, [&](const std::string &old) { return without_block(old, hash); }));
    return all;
}

Result<> set_gtk_glass() {
    constexpr Marks css{"/*", " */"};
    std::string file = xdg("XDG_CONFIG_HOME", ".config") + "/gtk-4.0/gtk.css";
    if (!glassy()) return rewrite(file, [&](const std::string &old) { return without_block(old, css); });
    if (auto made = make_folders(std::string(folder_of(file))); !made) return made;
    std::string text = with_block(without_block(text_of(file), css), css, "@import url(\"file://" + desktop_folder() + "/default/gtk/glass.css\");");
    return write_file(is_link(file) ? real_path(file) : file, text);
}

// ---- a whole theme
Result<> render_theme(const std::string &folder, const Palette &palette) {
    for (const auto &complaint : palette.complaints) note(complaint);
    if (palette.found) {
        Templates templates(palette.all);
        // The person's own templates first: what is there already is left alone.
        for (const std::string &from : {in_home(".config/entropy/themed"), desktop_folder() + "/default/themed"})
            for (const auto &[name, type] : entries(from)) {
                if (!name.ends_with(".tpl") || name.starts_with('.')) continue;
                std::string file = folder + "/" + name.substr(0, name.size() - 4);
                if (is_file(file)) continue;
                auto text = read_file(from + "/" + name, text_limit);
                if (!text) { note(text.error()); continue; }
                if (auto done = create_file(file, templates.render(*text)); !done) {
                    if (!one_file(done.error().code)) return done;
                    note(done.error());
                }
            }
    }
    if (std::string shell = folder + "/shell.toml"; is_file(shell)) {
        std::vector<std::string> names;
        for (const auto &[name, type] : entries(folder))
            if (name.starts_with("shell.") && name.ends_with(".toml") && name.size() > 11 && is_file(folder + "/" + name)) names.push_back(name);
        std::ranges::sort(names, before);
        names.resize(std::min<std::size_t>(names.size(), 256));     // each is put in by reading all of the file again
        auto said = read_file(shell, text_limit);
        if (!said) note(said.error());
        std::string text = std::move(said).value_or(std::string());
        for (const auto &name : names) {
            std::string section = name.substr(6, name.size() - 11);
            if (!std::ranges::all_of(section, [](char c) { return is_word(c) || c == '-'; })) continue;
            auto lines_of = read_file(folder + "/" + name, text_limit);
            if (lines_of && text.size() + lines_of->size() > text_limit) lines_of = fail(name + ": shell.toml gets larger than it may be");
            if (lines_of) text = with_section(text, section, *lines_of);
            else note(lines_of.error());
        }
        if (!names.empty())
            if (auto done = write_file(shell, text); !done) return done;
    }
    if (auto done = set_glass(folder); !done) return done;
    return fill_in(folder, palette);
}

}
