// Author: etonedemid
#include "follow.hpp"
#include "places.hpp"
#include "templates.hpp"
#include <algorithm>
#include <atomic>
#include <entropy/lock.hpp>
#include <entropy/run.hpp>
#include <entropy/text.hpp>
#include <thread>

using namespace entropy;

namespace theme {
namespace {

constexpr Rgb white{{255, 255, 255}}, black{{0, 0, 0}};

const Named &own_colors() {
    static const Named own = [] {
        Named out;
        for (auto [name, color] : std::initializer_list<std::pair<const char *, std::string_view>>{{"box", "#040202"}, {"text", "#ff6a60"}, {"pale", "#ffe8e0"}, {"dim", "#a83c3a"},
                 {"faint", "#5c1f22"}, {"well", "#140809"}, {"hot", "#e01414"}, {"bad", "#ff4848"}, {"note", "#c25a56"}, {"orange", "#e8602c"}, {"yellow", "#e0a040"},
                 {"green", "#8fb35a"}, {"cyan", "#4fb8b0"}, {"blue", "#8296dc"}, {"magenta", "#d8609a"}})
            out.emplace_back(name, parse(color).value());
        return out;
    }();
    return own;
}

constexpr unsigned as_number(const Rgb &c) { return static_cast<unsigned>(c.part[0]) << 16U | static_cast<unsigned>(c.part[1]) << 8U | static_cast<unsigned>(c.part[2]); }

// "#rrggbb" at the head of TEXT with no further hex digit behind it.
std::optional<Rgb> color_at(std::string_view text) { return text.size() > 7 && hex_digit(text[7]) >= 0 ? std::nullopt : parse(text.substr(0, 7)); }
bool has_color(std::string_view text) {
    for (std::size_t at = text.find('#'); at != std::string_view::npos; at = text.find('#', at + 1))
        if (color_at(text.substr(at))) return true;
    return false;
}

// The colors in a theme file: "section.key" and #rrggbb, keys of no section without a dot, in the order of the file.
Named section_colors(std::string_view text) {
    constexpr std::size_t most = 4096;      // every key is looked for among those before it
    Named out;
    std::string section;
    auto name_end = [](std::string_view s, bool dots) { return std::ranges::find_if_not(s, [&](char c) { return is_word(c) || c == '-' || (dots && c == '.'); }) - s.begin(); };
    for (std::string_view line : lines(text)) {
        line = trim_left(line);
        if (line.starts_with('[')) {
            line.remove_prefix(1);
            auto end = static_cast<std::size_t>(name_end(line, true));
            if (end && end < line.size() && line[end] == ']') section = std::string(line.substr(0, end)) + ".";
            continue;
        }
        auto end = static_cast<std::size_t>(name_end(line, false));
        std::string key = section + std::string(line.substr(0, end));
        line = trim_left(line.substr(end));
        if (!end || !line.starts_with('=')) continue;
        line = trim_left(line.substr(1));
        if (line.starts_with('"') || line.starts_with('\'')) line.remove_prefix(1);
        auto color = parse(line.substr(0, 7));
        if (!color || (line.size() > 7 && is_word(line[7]))) continue;
        auto had = std::ranges::find(out, key, &Named::value_type::first);
        if (had != out.end()) had->second = *color;
        else if (out.size() < most) out.emplace_back(std::move(key), *color);
    }
    return out;
}
std::optional<Rgb> look_up(const Named &colors, std::string_view name) {
    auto at = std::ranges::find(colors, name, &Named::value_type::first);
    return at == colors.end() ? std::nullopt : std::optional(at->second);
}

// A file as text, its line ends as ours are.
std::string clean(std::string text) {
    if (!text.contains('\r')) return text;
    replace_all(text, "\r\n", "\n");
    std::ranges::replace(text, '\r', '\n');
    return text;
}

// ---- the panels. Background and foreground are there.
struct Panels {
    Named colors;
    std::vector<std::string> said;      // by the theme itself
};
Panels panels(const Palette &palette, const Named &shell) {
    Rgb ground = palette.color("background").value(), letters = palette.color("foreground").value(), accent = palette.color("accent").value_or(letters);
    auto told = [&](std::string_view key, auto otherwise) {
        auto found = look_up(shell, key);
        return found ? *found : otherwise();
    };
    // Panels stand out from the windows: darker on a dark theme, lighter on a light one.
    Rgb box = told("hud.box", [&] {
        auto less = [&](std::size_t i) { return ground.part.at(i) / 1.6; };
        return light(ground) < light(letters) ? rounded(less(0), less(1), less(2)) : mix(ground, white, .5);
    });
    Rgb text = told("hud.text", [&] { return readable(look_up(shell, "popups.text").value_or(letters), box, letters, 4.5); });
    Rgb pale = told("hud.pale", [&] { return letters; });
    Rgb hot = told("hud.hot", [&] { return readable(accent, box, pale); });
    Panels out{{{"box", box}, {"text", text}, {"pale", pale}, {"dim", mix(text, box, .4)}, {"faint", mix(text, box, .65)}, {"well", mix(box, text, .07)}, {"hot", hot},
        {"bad", readable(palette.color("red").value_or(hot), box, pale)}, {"mark", hot}, {"focus", pale}, {"focus-text", box}, {"hot-text", box}}, {}};
    for (const auto &[key, color] : shell) {
        if (!key.starts_with("hud.")) continue;
        std::string name = key.substr(4);
        out.said.push_back(name);
        if (auto had = std::ranges::find(out.colors, name, &Named::value_type::first); had != out.colors.end()) had->second = color;
        else out.colors.emplace_back(name, color);
    }
    return out;
}

// The same names for windows, which stand on the theme's own background.
Named window_colors(const Palette &c, const Named &shell) {
    const Named &own = own_colors();
    if (std::ranges::all_of(std::array{"box", "text", "pale", "hot"}, [&](const char *k) { return look_up(shell, std::string("hud.") + k) == look_up(own, k); })) return own;
    Rgb box = c.color("background").value(), text = c.color("foreground").value(), pale = c.color("bright_foreground").value_or(text);
    if (contrast(pale, box) < contrast(text, box)) pale = text;
    Named out{{"box", box}, {"text", text}, {"pale", pale}, {"dim", mix(text, box, .4)}, {"faint", mix(text, box, .68)}, {"well", mix(box, text, .07)}, {"note", mix(text, box, .3)},
        {"hot", readable(c.color("accent").value_or(text), box, pale)}, {"bad", readable(c.color("red").value_or(text), box, pale)}};
    for (const char *name : {"orange", "yellow", "green", "cyan", "blue", "magenta"}) out.emplace_back(name, readable(c.color(name).value_or(text), box, pale));
    return out;
}

bool usable(const Palette &palette) { return palette.color("background") && palette.color("foreground"); }

// libadwaita's five shades of a color, 1 the lightest.
struct Shade {
    Rgb other;
    double share;
};
constexpr std::array<Shade, 5> five_shades{{{white, .4}, {white, .2}, {white, 0}, {black, .18}, {black, .35}}};

}

Rgb named(const Named &colors, std::string_view name) { return look_up(colors, name).value_or(Rgb{}); }

Result<> fill_in(const std::string &folder, const Palette &palette) {
    std::string file = folder + "/shell.toml";
    if (!palette.found || !is_file(file)) return {};
    if (!usable(palette)) { note("entropy-theme: no palette in " + folder); return {}; }
    std::string text = clean(text_of(file, text_limit));
    Panels made = panels(palette, section_colors(text));
    std::string more;
    for (const auto &[name, color] : made.colors)
        if (std::ranges::find(made.said, name) == made.said.end()) more += name + " = \"" + theme::text(color) + "\"\n";
    if (!more.empty()) {
        std::size_t at = 0;
        bool there = false;
        for (std::string_view line : lines(text)) {
            there = trim_left(line).starts_with("[hud]");
            at += line.size() + (there ? 0 : 1);
            if (there) break;
        }
        if (there) text.insert(at, "\n" + more.substr(0, more.size() - 1));
        else {
            text.erase(text.find_last_not_of('\n') + 1);
            text += "\n\n# From the palette, for Entropy's panels.\n[hud]\n" + more;
        }
        if (auto done = write_file(file, text); !done) return done;
    }
    file = folder + "/qtengine.colors";
    if (!is_file(file)) return {};
    std::string scheme = clean(text_of(file, text_limit));
    if (scheme.contains("[Entropy]")) return {};
    Named p = window_colors(palette, section_colors(text));
    scheme.erase(scheme.find_last_not_of('\n') + 1);
    scheme += "\n\n[Entropy]\n";
    for (std::string name : {"pale", "dim", "faint", "well", "hot", "bad"}) {
        std::string value = decimal(named(p, name));
        name.front() = to_upper(name.front());
        scheme += name + "=" + value + "\n";
    }
    return write_file(file, scheme);
}

// ---- programs
Exchange::Exchange(Named palette, const Palette &colors) : to(std::move(palette)) {
    const Named &own = own_colors();
    auto p = [&](std::string_view name) { return named(to, name); };
    auto put = [&](std::string_view from, const Rgb &color) { seen.insert_or_assign(as_number(parse(from).value()), color); };
    for (const auto &[name, color] : own) seen.insert_or_assign(as_number(color), p(name));
    auto bright = [&](const std::string &name) { return colors.color("bright_" + name).value_or(name == "red" ? p("bad") : p(name)); };
    put("#ff7a6e", bright("red")), put("#b2dc7c", bright("green")), put("#ffc966", bright("yellow")), put("#a8b8f4", bright("blue")), put("#ec80b2", bright("magenta")), put("#80e6dc", bright("cyan"));
    put("#1c0b0d", mix(p("box"), p("text"), .15)), put("#ffb0a0", p("blue")), put("#7a3320", colors.color("brown").value_or(p("orange"))), put("#3a0f12", mix(p("box"), p("text"), .2));
    // The mark, from its darkest dust to its core.
    put("#2a0a0c", mix(p("faint"), p("box"), .5)), put("#5c1316", p("faint")), put("#981010", mix(p("hot"), p("box"), .35)), put("#000000", black), put("#ffffff", white);
    for (auto [name, shades] : std::initializer_list<std::pair<const char *, std::array<const char *, 5>>>{
             {"blue", {"#a0b0e0", "#8ea0d8", "#7085c8", "#5a6db0", "#46568c"}}, {"green", {"#b8d088", "#a4c470", "#8fb35a", "#789a48", "#607c38"}},
             {"yellow", {"#f4cc90", "#ecb868", "#e0a040", "#c48a34", "#a07028"}}, {"orange", {"#ffa070", "#f4804c", "#e8602c", "#c44e22", "#a03e1a"}},
             {"magenta", {"#e090b8", "#d870a0", "#c8508a", "#a84074", "#80305a"}}})
        for (std::size_t i = 0; i < 5; ++i) put(shades.at(i), mix(p(name), five_shades.at(i).other, five_shades.at(i).share));
    for (const char *a : {"box", "pale"})
        for (const auto &[b, color] : own)
            for (int share = 1; share < 20 && b != a; ++share) mixed.push_back({mix(named(own, a), color, share / 20.0), mix(p(a), p(b), share / 20.0), a, b, share});
    // Of two that are as near, the first by name counts.
    std::ranges::stable_sort(mixed, [](const Mixed &x, const Mixed &y) { return std::tie(x.a, x.b, x.share) < std::tie(y.a, y.b, y.share); });
}
// A color that is no name's own is two of them mixed: which, and then the theme's two.
Rgb Exchange::find(const Rgb &color) const {
    auto off = [&](const Mixed &m) {
        int most = 0;
        for (std::size_t i = 0; i < 3; ++i) most = std::max(most, std::abs(m.looks.part.at(i) - color.part.at(i)));
        return most;
    };
    return std::ranges::min_element(mixed, {}, off)->becomes;
}
Rgb Exchange::color(const Rgb &from) {
    auto at = seen.find(as_number(from));
    return at != seen.end() ? at->second : seen.emplace(as_number(from), find(from)).first->second;
}

std::string Exchange::hex(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t at; (at = text.find('#')) != std::string_view::npos;) {
        out += text.substr(0, at);
        text.remove_prefix(at);
        auto found = color_at(text);
        if (found) out += theme::text(color(*found));
        else out += '#';
        text.remove_prefix(found ? 7 : 1);
    }
    return out += text;
}

namespace {
// Digits at the head of TEXT, taken off it. More than a color can have is 255.
std::optional<int> take_number(std::string_view &text) {
    std::size_t end = 0;
    while (end < text.size() && is_digit(text[end])) ++end;
    if (!end) return std::nullopt;
    int value = std::min(number<int>(text.substr(0, end)).value_or(255), 255);
    text.remove_prefix(end);
    return value;
}
bool take(std::string_view &text, std::string_view what) {
    if (!text.starts_with(what)) return false;
    text.remove_prefix(what.size());
    return true;
}
// ", " or "," or " ", or "" when it is none of them.
std::string_view take_gap(std::string_view &text) {
    for (std::string_view gap : {", ", ",", " "})
        if (take(text, gap)) return gap;
    return {};
}
}

std::string Exchange::all(std::string_view from) {
    std::string text = hex(from), out;
    out.reserve(text.size());
    std::string_view rest = text;
    while (!rest.empty()) {
        std::string_view now = rest, gap;
        std::array<int, 3> part{};
        bool good = false;
        if (take(now, "38;2;") || take(now, "48;2;")) {
            gap = ";";
            good = true;
        } else if (take(now, "rgba(") || take(now, "rgb(")) good = true;
        std::string_view head = rest.substr(0, rest.size() - now.size());
        for (std::size_t i = 0; good && i < 3; ++i) {
            if (i && gap == ";") good = take(now, ";");
            else if (i) {
                std::string_view found = take_gap(now);
                if (i == 1) gap = found;
                good = !found.empty();
            }
            auto value = good ? take_number(now) : std::nullopt;
            good = value.has_value();
            part.at(i) = value.value_or(0);
        }
        if (!good) { out += rest.front(); rest.remove_prefix(1); continue; }
        (out += head) += decimal(color(Rgb{part}), gap);
        rest = now;
    }
    return out;
}

std::string css_meanings(std::string_view css, const Named &p) {
    std::string out;
    out.reserve(css.size());
    // --NAME-color: #... and @define-color NAME_color #..., with bg or fg before "color", and --red-1 and red_1.
    auto dash = [](std::string_view &s) { return take(s, "-") || take(s, "_"); };
    auto meaning = [&](std::string_view now) -> std::optional<Rgb> {
        for (auto [name, color] : std::initializer_list<std::pair<std::string_view, std::string_view>>{{"destructive", "bad"}, {"error", "bad"}, {"warning", "yellow"}, {"success", "green"}}) {
            std::string_view s = now;
            if (!take(s, name) || !dash(s)) continue;
            bool letters = take(s, "fg");
            if ((letters || take(s, "bg")) && !dash(s)) continue;
            if (take(s, "color")) return named(p, letters ? "box" : color);
        }
        return std::nullopt;
    };
    while (!css.empty()) {
        std::string_view now = css;
        bool variable = take(now, "--");
        std::optional<Rgb> color;
        if (variable || take(now, "@define-color ")) {
            std::string_view name = now;
            if (take(now, variable ? "red-" : "red_") && !now.empty() && now.front() >= '1' && now.front() <= '5') {
                const Shade &shade = five_shades.at(static_cast<std::size_t>(now.front() - '1'));
                color = mix(named(p, "bad"), shade.other, shade.share);
                now.remove_prefix(1);
            } else if (color = meaning(name); color) now = name.substr(name.find("color") + 5);
            take(now, ":");
            std::string_view value = trim_left(now);
            if (value.size() == now.size() || !parse(value.substr(0, 7))) color.reset();
            now = value;
        }
        if (!color) { out += css.front(); css.remove_prefix(1); continue; }
        (out += css.substr(0, css.size() - now.size())) += text(*color);
        css = now.substr(7);
    }
    return out;
}

// ---- the folder
namespace {

const std::string usr = "/usr/share/";

// Files of a folder nobody reads yet. The first that fails is kept: with one missing the folder is not used.
struct Writer {
    std::string root;
    Result<> all{};
    void operator()(const std::string &name, std::string_view text) {
        const std::string file = root + name;
        if (all) all = make_folders(std::string(folder_of(file)));
        if (all) all = create_file(file, text);
    }
};

// A line that changes when one of FILES is installed anew: whether what was made from them is still of use.
std::string stamp_of(std::initializer_list<std::string> files) {
    std::string out;
    for (const std::string &file : files)
        if (auto s = status(file)) out += std::to_string(s->st_ino) + "-" + std::to_string(s->st_ctim.tv_sec) + "." + std::to_string(s->st_ctim.tv_nsec) + " ";
    return out + "\n";
}

// GTK does not color what is not symbolic, so the drawings themselves carry the color. Folders and links are the packaged ones.
struct Drawing {
    std::string from, to;
};
Result<> icon_tree(const std::string &from, const std::string &to, bool fresh, std::vector<Drawing> &drawings, int depth = 0) {
    if (depth > 8) return fail("the icons lie too deep");
    if (fresh)
        if (auto made = make_folders(to); !made) return made;
    auto folder = open_folder(from);
    if (!folder) return std::unexpected(std::move(folder.error()));
    auto all = entries(*folder);
    if (!all) return std::unexpected(std::move(all.error()));
    for (const auto &[name, type] : *all) {
        if (type == DT_DIR) {
            if (name == "cursors" || name == "hyprcursors") continue;       // the pointer stays in /usr
            if (auto done = icon_tree(from + "/" + name, to + "/" + name, fresh, drawings, depth + 1); !done) return done;
        } else if (type == DT_LNK) {
            if (fresh && ::symlink(link_text(from + "/" + name).c_str(), (to + "/" + name).c_str())) return failed(errno, "cannot make a link in", to);
        } else if (name.ends_with(".svg")) drawings.push_back({from + "/" + name, to + "/" + name});
        else if (name == "index.theme" && fresh)
            if (auto done = create_file(to + "/" + name, text_of(from + "/" + name)); !done) return done;
    }
    return {};
}

Result<> draw_icons(const std::string &to, bool fresh, Exchange &change) {
    std::vector<Drawing> drawings;
    if (auto done = icon_tree(usr + "icons/Entropy", to, fresh, drawings); !done) return done;
    std::atomic<bool> good = true;
    {
        // The time goes into the file system, and four of them do not get into each other's way there.
        std::vector<std::jthread> hands;
        for (std::size_t hand = 0; hand < 4; ++hand)
            hands.emplace_back([&, hand, mine = change]() mutable {
                for (std::size_t i = hand; i < drawings.size() && good; i += 4)
                    try {
                        auto text = read_file(drawings[i].from);
                        // This tree is nobody's yet, so its files are written over.
                        Fd file(open_raw(AT_FDCWD, drawings[i].to, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW));
                        if (!text || !file || !write_all(file, mine.hex(*text), drawings[i].to)) good = false;
                    } catch (...) { good = false; }
            });
    }
    if (!good) return fail("cannot draw the icons in " + to);
    if (fresh) (void)run({.words = {"gtk-update-icon-cache", "-qf", to}, .time = std::chrono::seconds(20)});
    // Programs look for new icons when the folder is newer than what they know, and use the cache only when it is as new as that.
    for (const std::string &name : {to + "/icon-theme.cache", to}) (void)::utimensat(AT_FDCWD, name.c_str(), nullptr, 0);
    (void)::utimensat(AT_FDCWD, (to + "/icon-theme.cache").c_str(), nullptr, 0);
    return {};
}

}

Result<> write_look() {
    if (auto made = make_folders(entropy_state("")); !made) return made;
    // The session's start and a change of theme may both want to.
    auto lock = Lock::take(entropy_state("look.lock"), Deadline(std::chrono::seconds(60)));
    if (!lock) return std::unexpected(std::move(lock.error()));
    // Read now that nobody else writes: who waited longest would else land last with an older theme.
    Palette palette = read_palette(current("theme/colors.toml"));
    if (!usable(palette)) return fail("no palette in " + current("theme"));
    Named shell = section_colors(clean(text_of(current("theme/shell.toml"), text_limit)));
    Named p = window_colors(palette, shell);
    Exchange change(p, palette);
    bool own = p == own_colors(), dark = light(named(p, "box")) < light(named(p, "text"));
    std::string next = entropy_state("look.new"), look = entropy_state("look"), spare = entropy_state("look.icons");

    // For scripts: one color a line, of the panels and of the windows.
    std::string list;
    for (const auto &[name, color] : panels(palette, shell).colors) list += name + "=" + text(color) + "\n";
    for (const auto &[name, color] : p) list += "window-" + name + "=" + text(color) + "\n";

    // Made from the same colors and the same files, it is still good. The first line is about the icons alone.
    std::string stamp_file = entropy_state("look.stamp"), had = text_of(stamp_file);
    std::string stamp = stamp_of({usr + "icons/Entropy", usr + "icons/Entropy/index.theme", usr + "icons/Entropy/icon-theme.cache"});
    bool same_icons = first_line(had) == first_line(stamp);
    stamp += stamp_of({"/usr/bin/entropy-theme", "/etc/xdg/entropy/lazygit.yml", "/usr/share/entropy/logo/logo.ansi", "/etc/mpv/mpv.conf", "/etc/mpv/script-opts/osc.conf",
        "/etc/mpv/script-opts/console.conf", usr + "themes/Entropy/gtk-3.0/gtk.css", usr + "themes/Entropy/gtk-4.0/gtk.css", usr + "gtksourceview-5/styles/entropy.xml",
        usr + "nvim/site/colors/entropy.lua", usr + "fcitx5/themes/entropy/theme.conf", usr + "org.kde.syntax-highlighting/themes/entropy.theme", "/etc/xdg/fastfetch/config.jsonc"});
    for (const auto &[name, value] : palette.all) stamp += name + "=" + value + "\n";
    // What an earlier run left when it was cut off. The spare tree loses its name before it goes: half of one would pass for a whole one.
    std::string old = entropy_state("look.old");
    auto drop_spare = [&]() -> Result<> {
        if (auto gone = remove_tree(old); !gone) return gone;
        if (!::rename(spare.c_str(), old.c_str())) return remove_tree(old);
        return errno == ENOENT ? Result<>{} : failed(errno, "cannot put away", spare);
    };
    for (const std::string &left : {next, old})
        if (auto gone = remove_tree(left); !gone) return gone;
    if (own || !same_icons)
        if (auto gone = drop_spare(); !gone) return gone;
    if (stamp + list == had && text_of(look + "/palette") == list && is_file(entropy_state("xdg/fastfetch/config.jsonc")) && (own || is_file(look + "/share/icons/Entropy/index.theme"))) return {};

    if (auto made = make_folders(next); !made) return made;
    Writer write{.root = next + "/"};
    // One packaged file, exchanged. One that is not installed is left out.
    auto packaged = [&](const std::string &from, const std::string &to, auto finish) {
        if (auto text = read_file(from)) write(to, finish(change.all(clean(std::move(*text)))));
    };
    auto as_it_is = [](std::string text) { return text; };

    write("palette", list);
    packaged("/etc/xdg/entropy/lazygit.yml", "lazygit.yml", as_it_is);
    packaged("/usr/share/entropy/logo/logo.ansi", "logo.ansi", as_it_is);
    // mpv.conf includes this one. script-opts here come before the files in /etc/mpv/script-opts; bare, a # would start a comment.
    std::string mpv;
    auto colored = [&](const std::string &file, auto line_of) {
        std::string text = change.all(clean(text_of("/etc/mpv/" + file)));
        for (std::string_view line : lines(text))
            if (!line.starts_with('#') && has_color(line)) mpv += line_of(std::string(line)) + "\n";
    };
    colored("mpv.conf", as_it_is);
    for (std::string script : {"osc", "console"}) colored("script-opts/" + script + ".conf", [&](const std::string &line) { return "script-opts-append=\"" + script + "-" + line + "\""; });
    write("mpv.conf", mpv.empty() ? "\n" : mpv);

    // The entropy theme has the rest in /usr already.
    if (!own) {
        for (std::string version : {"gtk-3.0", "gtk-4.0"}) {
            std::string folder = "themes/Entropy/" + version;
            packaged(usr + folder + "/gtk.css", "share/" + folder + "/gtk.css", [&](std::string css) { return css_meanings(css, p); });
            if (auto text = read_file(usr + folder + "/settings.ini")) {
                std::string settings;
                for (std::string_view line : lines(*text)) {
                    constexpr std::string_view key = "gtk-application-prefer-dark-theme";
                    std::size_t at = line.find(key);
                    std::string_view value = at == std::string_view::npos ? std::string_view() : trim_left(line.substr(at + key.size()));
                    if (value.starts_with('=')) {
                        value = trim_left(value.substr(1));
                        settings += line.substr(0, line.size() - value.size());
                        settings += dark ? '1' : '0';
                        while (!value.empty() && is_word(value.front())) value.remove_prefix(1);
                        line = value;
                    }
                    (settings += line) += '\n';
                }
                write("share/" + folder + "/settings.ini", settings);
            }
        }
        if (::symlink((usr + "themes/Entropy/assets").c_str(), (next + "/share/themes/Entropy/assets").c_str())) note("entropy-theme: no pictures for GTK's theme");
        write("share/themes/Entropy/index.theme", text_of(usr + "themes/Entropy/index.theme"));
        for (std::string file : {"gtksourceview-4/styles/entropy.xml", "gtksourceview-5/styles/entropy.xml", "nvim/site/colors/entropy.lua", "fcitx5/themes/entropy/theme.conf"})
            packaged(usr + file, "share/" + file, [&](std::string text) {
                replace_all(text, "name=\"variant\">dark<", dark ? "name=\"variant\">dark<" : "name=\"variant\">light<");
                return text;
            });
        packaged(usr + "org.kde.syntax-highlighting/themes/entropy.theme", "share/org.kde.syntax-highlighting/themes/entropy.theme", [&](std::string text) {
            constexpr std::string_view key = "\"revision\": ";      // of two with one name KDE takes the newer
            if (std::size_t at = text.find(key); at != std::string::npos) {
                std::size_t from = at + key.size(), end = from;
                while (end < text.size() && is_digit(text[end])) ++end;
                text.replace(from, end - from, std::to_string(number<int>(std::string_view(text).substr(from, end - from)).value_or(1) % 1'000'000 + 1));
            }
            return text;
        });
        // The tree is 26,000 files, 100 MB. One that is out of use is kept beside, and only its drawings are written again. The
        // entropy theme needs none, and then none stays.
        std::string tree = next + "/share/icons/Entropy";
        Result<> drawn = make_folders(next + "/share/icons");
        bool again = drawn && is_folder(spare + "/Entropy") && draw_icons(spare + "/Entropy", false, change) && !::rename((spare + "/Entropy").c_str(), tree.c_str());
        if (drawn && !again) {
            (void)drop_spare();     // one that cannot be used would stand in the way of every change to come
            drawn = draw_icons(tree, true, change);
        }
        if (!drawn) {
            (void)remove_tree(next);
            return drawn;
        }
    }
    if (!write.all) {
        (void)remove_tree(next);
        return write.all;
    }
    // The stamp of what goes: ended between here and the last line, the next run starts over.
    (void)::unlink(stamp_file.c_str());
    if (auto done = swap_names(next, look); !done) return done;
    // What was in use until now lies in look.new.
    if (std::string tree = next + "/share/icons/Entropy"; same_icons && !own && is_folder(tree) && !exists(spare + "/Entropy"))
        if (make_folders(spare)) (void)::rename(tree.c_str(), (spare + "/Entropy").c_str());
    if (auto gone = remove_tree(next); !gone) note(gone.error());
    if (auto config = read_file("/etc/xdg/fastfetch/config.jsonc")) {
        std::string text = change.all(clean(std::move(*config)));
        replace_all(text, "/usr/share/entropy/logo/logo.ansi", look + "/logo.ansi");
        std::string file = entropy_state("xdg/fastfetch/config.jsonc");
        if (auto made = make_folders(std::string(folder_of(file))); !made) return made;
        if (auto done = write_if_new(file, text); !done) return std::unexpected(std::move(done.error()));
    }
    return write_file(stamp_file, stamp + list);
}

// ---- Discord, as /usr/lib/entropy/discord/colors has it: from what the two files say, not from the names filled in.
Result<> write_discord() {
    std::string state = xdg("XDG_STATE_HOME", ".local/state") + "/entropy/discord", ours = state + "/sunbird";
    if (exists(state + "/off") || !is_folder(ours) || link_text(state + "/home") != ours) return {};
    Named said = section_colors(text_of(current("theme/colors.toml"), text_limit));
    for (auto &[key, color] : section_colors(text_of(current("theme/shell.toml"), text_limit)))
        if (key.contains('.')) said.emplace_back(std::move(key), color);
    auto has = [&](std::string_view key) { return look_up(said, key).has_value(); };
    auto get = [&](std::string_view key, const Rgb &otherwise) { return look_up(said, key).value_or(otherwise); };
    // Cut off, not rounded to even: these are the shell's sums (Hud.qml).
    auto half_up = [](const Rgb &a, const Rgb &b, double share) {
        auto one = [&](std::size_t i) { return static_cast<int>(a.part.at(i) * (1 - share) + b.part.at(i) * share + 0.5); };
        return Rgb{{one(0), one(1), one(2)}};
    };
    Named made(own_colors().begin(), own_colors().begin() + 8);
    if (!has("hud.box") && has("background")) {
        Rgb box = half_up(get("background", black), black, .375), pale = get("foreground", named(made, "pale")), letters = get("popups.text", pale), hot = get("accent", letters);
        made = {{"box", box}, {"text", letters}, {"pale", pale}, {"dim", half_up(letters, box, .4)}, {"faint", half_up(letters, box, .65)}, {"well", half_up(box, letters, .07)}, {"hot", hot}, {"bad", get("red", hot)}};
    }
    for (auto &[name, color] : made) color = get("hud." + name, color);
    for (auto [name, color] : std::initializer_list<std::pair<const char *, std::string_view>>{{"orange", "#e8602c"}, {"yellow", "#e0a040"}, {"green", "#8fb35a"}, {"cyan", "#4fb8b0"}, {"blue", "#7085c8"}, {"magenta", "#c8508a"}})
        made.emplace_back(name, get(name, parse(color).value()));

    std::string list, css = "/**\n * @name entropy\n * @author etonedemid\n * @description The red start-up log. Made by /usr/lib/entropy/discord/colors, do not edit.\n */\n:root {\n";
    for (const auto &[name, color] : made) {
        list += (list.empty() ? "" : " ") + name + "=" + text(color).substr(1);
        css += "  --e-" + name + ": " + text(color) + "fe;\n";
    }
    css += " ";
    // The last two digits are orders for the drawing programs (ink.wgsl).
    for (auto [name, from, order] : std::initializer_list<std::array<std::string_view, 3>>{{"off", "text", "fd"}, {"on", "pale", "fc"}, {"none", "", "fb"}, {"rest", "faint", "fa"}, {"full", "pale", "f9"},
             {"over", "well", "f8"}, {"dash", "faint", "f7"}, {"veil", "box", "f6"}, {"mark", "pale", "f5"}, {"section", "text", "f3"}, {"tag", "hot", "f2"}})
        (((css += " --e-") += name) += ": " + text(named(made, from))).append(order) += ";";
    css += "\n  --radius-scale: 0;\n}\n" + text_of("/usr/share/entropy/discord/theme.css");
    // The plain letters go on the end unless the drawing library has drawn ours for this very client.
    const std::string mark = text_of(ours + "/scene-ok");
    auto drawn = words(first_line(mark));
    std::string client(drawn.size() > 1 ? drawn[1] : "");
    auto now = client.empty() ? std::nullopt : status(client);
    if (!now || drawn.front() != std::to_string(now->st_size) + "-" + std::to_string(now->st_mtim.tv_sec)) css += text_of("/usr/share/entropy/discord/safe.css");
    if (auto done = write_if_new(ours + "/colors", list + "\n"); !done) return std::unexpected(std::move(done.error()));
    if (auto done = write_if_new(ours + "/themes/entropy.theme.css", css); !done) return std::unexpected(std::move(done.error()));
    return {};
}

}
