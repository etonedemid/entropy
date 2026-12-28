// Author: etonedemid
// entropy-font-set and entropy-display-text-size: the desktop's monospace font and the size of its text.
#include "common.hpp"
#include "edits.hpp"
#include <cmath>

namespace settings {
namespace {

std::string dot(std::string_view under) { return home() + "/.config/" + std::string(under); }
bool there(const std::string &program_name) { return !program(program_name).empty(); }
bool running(const std::string &name) {
    auto got = ask({.words = {"pgrep", "-x", name}});
    return got && got->code == 0;
}

// PATH through CHANGE, where it is a plain file. A link stays a link.
template <class F> bool change(const std::string &path, F with) {
    auto text = read_file(path, small_file);
    if (!text) {
        if (exists(path)) fail_as(text.error().text);
        return false;
    }
    const std::string now = with(std::string_view(*text));
    if (now == *text) return true;
    if (auto done = save(path, now); !done) { fail_as(done.error().text); return false; }
    return true;
}
bool kitty_change(std::string_view key, std::string_view value) {
    const std::string dir = dot("kitty"), path = dir + "/kitty.conf";
    if (auto made = make_folders(dir); !made) { fail_as(made.error().text); return false; }
    if (!exists(path)) {
        if (auto done = save(path, edits::kitty({}, key, value)); !done) { fail_as(done.error().text); return false; }
        return true;
    }
    return change(path, [&](std::string_view t) { return edits::kitty(t, key, value); });
}
void signal_program(std::string signal, std::string name) { (void)ask({.words = {"pkill", std::move(signal), std::move(name)}}); }

constexpr int smallest = 9, largest = 20;
constexpr std::string_view schema = "org.gnome.desktop.interface", scale_key = "text-scaling-factor";

std::string size_usage() {
    return "Usage: entropy-display-text-size [size|reset]\n  (no args)   print the current text size, GTK factor, and terminal size\n"
           "  <size>      set text size in px (9\xe2\x80\x93" "20); shell + GTK + terminals together\n"
           "  reset       return all three to their defaults (12px / 1.0 / 9pt)\n";
}
void gsettings(std::vector<std::string> words) {
    words.insert(words.begin(), "gsettings");
    (void)ask({.words = std::move(words), .time = seconds(10)});
}
std::string setting(std::string_view key) { return capture({"gsettings", "get", std::string(schema), std::string(key)}, seconds(10), false).text; }
// Point size of GTK's interface font, 'Adwaita Sans 11'.
double interface_points() {
    std::string name = setting("font-name");
    if (name.ends_with('\'')) name.pop_back();
    const std::string_view last = std::string_view(name).substr(name.rfind(' ') + 1);
    const auto points = number<double>(last);
    const bool plain = std::ranges::all_of(last, [](char c) { return is_digit(c) || c == '.'; });
    return plain && !last.empty() && is_digit(last.front()) && is_digit(last.back()) && points && *points > 0 && *points < 1000 ? *points : 11;
}

// The terminals' configs. The family is font-set's.
void set_terminals(int points) {
    const std::string pt = std::to_string(points);
    change(dot("alacritty/alacritty.toml"), [&](std::string_view t) {
        return edits::each_line(t, [&](std::string_view line) { return edits::starts(line, "size", "=", true) ? "size = " + pt : std::string(line); });
    });
    if (is_file(dot("kitty/kitty.conf")) || there("kitty")) {
        kitty_change("font_size", pt + ".0");
        signal_program("-USR1", "kitty");
    }
    if (is_file(dot("ghostty/config"))) {
        change(dot("ghostty/config"), [&](std::string_view t) {
            return edits::each_line(t, [&](std::string_view line) { return line.starts_with("font-size = ") ? "font-size = " + pt : std::string(line); });
        });
        signal_program("-SIGUSR2", "ghostty");
    }
    if (!is_file(dot("foot/foot.ini"))) return;
    change(dot("foot/foot.ini"), [&](std::string_view t) { return edits::sizes(t, pt); });
    // Foot reads its size at start only: one notice, written over while sizes are tried.
    if (!running("foot")) return;
    const std::string file = runtime_dir() + "/entropy-display-text-size.foot-notif-id";
    std::vector<std::string> words{"entropy-notification-send", translated({"display.restartFootForFontSize"})};
    std::string before = text_of(file, 64);
    before.resize(std::min(before.size(), before.find('\n')));
    if (number<unsigned>(before)) words.insert(words.end(), {"-r", before});
    words.push_back("-p");
    const Answer got = capture(std::move(words), seconds(30), false);
    if (!got.code && number<unsigned>(got.text)) (void)write_file(file, got.text + "\n");
}
// The size in the first terminal config there is.
std::string terminal_points() {
    auto first = [](const std::string &path, auto value_of) {
        for (std::string_view line : lines(std::string_view(path))) {
            const std::string_view found = value_of(line);
            if (!found.empty()) return std::string(found);
        }
        return std::string();
    };
    auto numbers = [](std::string_view s) {
        std::size_t end = 0;
        while (end < s.size() && (is_digit(s[end]) || s[end] == '.')) ++end;
        return s.substr(0, end);
    };
    if (is_file(dot("ghostty/config"))) {
        const std::string text = text_of(dot("ghostty/config"), small_file);
        return first(text, [&](std::string_view l) { return l.starts_with("font-size = ") ? numbers(l.substr(12)) : std::string_view(); });
    }
    if (is_file(dot("alacritty/alacritty.toml"))) {
        const std::string text = text_of(dot("alacritty/alacritty.toml"), small_file);
        return first(text, [&](std::string_view l) {
            return edits::starts(l, "size", "=", true) ? numbers(trim_left(l.substr(l.find('=') + 1))) : std::string_view();
        });
    }
    if (is_file(dot("kitty/kitty.conf"))) {
        const std::string text = text_of(dot("kitty/kitty.conf"), small_file);
        std::string last = "9";
        for (std::string_view line : lines(std::string_view(text)))
            if (edits::sets(line, "font_size"))
                if (auto found = numbers(trim_left(trim_left(line).substr(9))); !found.empty()) last = found;
        return last;
    }
    if (is_file(dot("foot/foot.ini"))) {
        const std::string text = text_of(dot("foot/foot.ini"), small_file);
        return first(text, [&](std::string_view l) {
            const std::size_t at = l.find(":size=");
            return at == std::string_view::npos ? std::string_view() : numbers(l.substr(at + 6));
        });
    }
    return there("kitty") ? "9" : "";
}


int set_font(const std::string &name, bool headless) {
    const Answer known = capture({"fc-list"}, seconds(30), true, 16U << 20U);
    // A name with a line end in it would be several names to search for, and lines in the configs.
    if (std::ranges::any_of(name, [](char c) { return static_cast<unsigned char>(c) < 0x20; }) || !lower(known.text).contains(lower(name))) {
        say("Font '" + name + "' not found.");
        return 1;
    }
    std::string toml;
    for (char c : name) {
        if (c == '\\' || c == '"') toml += '\\';
        toml += c;
    }
    bool good = true;
    if (is_file(dot("alacritty/alacritty.toml"))) good &= change(dot("alacritty/alacritty.toml"), [&](std::string_view t) { return edits::quoted(t, "family = ", toml); });
    if (is_file(dot("kitty/kitty.conf")) || there("kitty")) {
        good &= kitty_change("font_family", name);
        if (!headless) signal_program("-USR1", "kitty");
    }
    if (is_file(dot("ghostty/config"))) {
        good &= change(dot("ghostty/config"), [&](std::string_view t) { return edits::quoted(t, "font-family = ", toml); });
        if (!headless) signal_program("-SIGUSR2", "ghostty");
    }
    if (is_file(dot("foot/foot.ini")))
        // The size of the first font stays, not a fallback's; 9 when none is set.
        good &= change(dot("foot/foot.ini"), [&](std::string_view t) {
            std::string size = edits::foot_size(t);
            if (size.empty()) size = "9";
            return edits::each_line(t, [&](std::string_view line) { return line.starts_with("font=") ? "font=" + name + ":size=" + size : std::string(line); });
        });
    // fontconfig is what the shell, Qt and everything that asks for "monospace" read.
    const std::string config = dot("fontconfig/fonts.conf");
    auto old = read_file(config, small_file);
    if (!old && exists(config)) return fail_as(old.error().text + "; left as it is");
    if (auto made = make_folders(std::string(folder_of(config))); !made) return fail_as(made.error().text);
    if (old && !trim(std::string_view(*old)).empty() && !edits::well_formed(edits::without_comments(*old))) {
        // It has no effect as it is, and would have none with our rule in it.
        if (auto kept = save(config + ".old", *old); !kept) return fail_as(kept.error().text);
        fail_as(config + " has a mistake in it and is now fonts.conf.old");
    }
    if (auto done = save(config, edits::fontconfig(old ? std::string_view(*old) : std::string_view(), name)); !done) return fail_as(done.error().text);
    if (headless) return good ? 0 : 1;
    through({"entropy-restart-shell"}, minutes(3));
    for (auto [process, title] : {std::pair{"ghostty", "Ghostty"}, {"foot", "Foot"}})
        if (running(process)) notify({"-g", "\xee\x99\x99", translated({"font.restartToSeeChange", title})});
    return through({"entropy-hook", "font-set", name});
}

}

int font_set(Words words) {
    const std::string name = words.empty() ? std::string() : words[0];
    if (name == "-h" || name == "--help") return say("Usage: entropy-font-set <font-name>");
    if (name.empty()) return complain("Usage: entropy-font-set <font-name>");
    return set_font(name, environment("ENTROPY_FONT_HEADLESS") == "1");
}

int text_size(Words words) {
    const std::string word = words.empty() ? std::string() : words[0], config = home() + "/.config/entropy/shell.toml";
    if (word == "-h" || word == "--help") return put(1, size_usage()) ? 0 : 1;
    if (word.empty()) {
        const std::string text = text_of(config, small_file);
        const std::string size = edits::base_size(text), factor = setting(scale_key), term = terminal_points();
        return say("text size: " + (size.empty() ? "12 (default)" : size) + " px\ngtk text-scaling-factor: " + factor + "\nterminal font: " + (term.empty() ? "n/a" : term) + " pt");
    }
    auto base = [&](std::string_view size) -> Result<> {
        if (size.empty() && !is_file(config)) return {};
        auto text = read_file(config, small_file);
        if (!text && exists(config)) return std::unexpected(std::move(text.error()));
        if (auto made = make_folders(std::string(folder_of(config))); !made) return made;
        return save(config, !text ? "[font]\nbase-size = " + std::string(size) + "\n" : edits::with_base_size(*text, size));
    };
    if (word == "reset" || word == "default") {
        const auto good = base("");
        if (!good) fail_as(good.error().text);
        gsettings({"reset", std::string(schema), std::string(scale_key)});
        set_terminals(9);
        return good ? 0 : 1;
    }
    const auto size = std::ranges::all_of(word, is_digit) ? number<int>(word) : std::nullopt;
    if (!size || *size < smallest || *size > largest) {
        put(2, "Size must be an integer between 9 and 20 (px).\n" + size_usage());
        return 1;
    }
    if (auto good = base(std::to_string(*size)); !good) return fail_as(good.error().text);
    // GTK: 12px is 1.0, in whole points of the interface font: fractions clip GTK4's menus on screens of scale 1.
    const double points = interface_points();
    std::array<char, 32> factor{};
    std::snprintf(factor.data(), factor.size(), "%.4f", std::trunc(points * *size / 12 + 0.5) / points);
    gsettings({"set", std::string(schema), std::string(scale_key), factor.data()});
    set_terminals((*size * 9 * 2 + 12) / 24);     // 12px is 9pt, rounded
    return 0;
}

}
