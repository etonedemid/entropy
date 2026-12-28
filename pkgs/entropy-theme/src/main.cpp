// Author: etonedemid
// Entropy's theme program (docs/theme.md). It answers to its own words and to the names of the scripts it took over: each of those
// is a file that names this program as its interpreter, so the first word is then the path of that file.
#include "apps.hpp"
#include "change.hpp"
#include "colors.hpp"
#include "follow.hpp"
#include "icons.hpp"
#include "places.hpp"
#include "templates.hpp"
#include "wallpaper.hpp"
#include <algorithm>
#include <climits>
#include <clocale>
#include <csignal>
#include <cwchar>
#include <cwctype>
#include <entropy/hypr.hpp>
#include <entropy/run.hpp>
#include <functional>
#include <span>

using namespace entropy;

namespace theme {
namespace {

using Words = std::vector<std::string>;

bool heard = true;      // everything we print found its way out
void print(std::string_view text) { heard = write_all(1, text, "the answer").has_value() && heard; }
void print_line(std::string text) { print(text += '\n'); }
int ended(const Result<> &done) {
    if (!done) note(done.error().text);
    return done ? 0 : 1;
}

// tokyo-night is Tokyo Night. An accented letter between a and z gets its capital too, as with the script's sed.
std::string title(const std::string &name) {
    const locale_t theirs = ::newlocale(LC_CTYPE_MASK | LC_COLLATE_MASK, "", nullptr), ours = theirs ? ::uselocale(theirs) : nullptr;
    std::string out;
    bool first = true;
    for (std::string_view rest = name; !rest.empty();) {
        std::mbstate_t state{};
        wchar_t letter = 0;
        const std::size_t size = first ? std::mbrtowc(&letter, rest.data(), rest.size(), &state) : 0;
        std::array<char, MB_LEN_MAX> capital{};
        const std::array<wchar_t, 2> one{letter, 0};
        if (size > 1 && size <= rest.size() && std::iswlower(static_cast<std::wint_t>(letter)) && std::wcscoll(one.data(), L"a") > 0 && std::wcscoll(one.data(), L"z") <= 0) {
            const std::size_t made = std::wcrtomb(capital.data(), static_cast<wchar_t>(std::towupper(static_cast<std::wint_t>(letter))), &state);
            out.append(capital.data(), made <= capital.size() ? made : 0);
            rest.remove_prefix(size), first = false;
            continue;
        }
        const char c = rest.front();
        out += c == '-' ? ' ' : first ? to_upper(c) : c;
        rest.remove_prefix(1), first = c == '-';
    }
    if (theirs) ::uselocale(ours), ::freelocale(theirs);
    return out;
}

Palette palette_in(const std::string &folder) { return read_palette(folder + "/colors.toml"); }

int color(const Words &words) {
    const std::string usage = "Usage: entropy-theme-color [--file <colors.toml>] (--all | --raw | <key> [fallback])";
    std::string file = current("theme/colors.toml"), what, key, otherwise;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words[i];
        if (word == "--file") {
            if (++i == words.size()) { note(usage); return 1; }
            file = words[i];
        } else if (word == "--all" || word == "--raw") what = word;
        else if (word == "-h" || word == "--help") { print_line(usage); return 0; }
        else if (key.empty()) key = word;
        else if (otherwise.empty()) otherwise = word;
        else { note(usage); return 1; }
    }
    if (what.empty() == key.empty()) { note(usage); return 1; }
    Palette palette = read_palette(file);
    for (const auto &complaint : palette.complaints) note(complaint);
    std::string out;
    if (what == "--raw") for (const auto &[name, value] : palette.raw) out += name + "\t" + value + "\n";
    if (what == "--all") for (const auto &[name, value] : palette.all) out += name + "\t" + value + "\n";
    print(out);
    if (!what.empty()) return 0;
    // The other name first, then the other word as it stands.
    std::string value(palette[key]);
    if (value.empty()) value = palette[otherwise];
    if (value.empty()) value = otherwise;
    if (value.empty()) return 1;
    print_line(value);
    return 0;
}

int list(const Words &words) {
    std::vector<std::string> names;
    for (auto &[name, type] : entries(in_home(".config/entropy/themes")))
        if (type == DT_DIR || type == DT_LNK) names.push_back(std::move(name));
    // Entropy offers the few that /etc/entropy/themes names. Without that file, all of them.
    auto chosen = read_file("/etc/entropy/themes");
    auto offered = chosen ? lines(*chosen) : std::vector<std::string_view>();
    std::string folder = desktop_folder() + "/themes/";
    for (const auto &[name, type] : entries(folder)) {
        if (name.starts_with('.') || !is_folder(folder + name) || (chosen && std::ranges::find(offered, name) == offered.end())) continue;
        // One made for other hardware is not offered here.
        if (is_file(folder + name + "/hardware") && run({.words = {"entropy-theme-available", name}}).value_or(Answer{1, {}}).code) continue;
        names.push_back(name);
    }
    std::ranges::sort(names, before);
    names.erase(std::ranges::unique(names).begin(), names.end());
    bool folders = !words.empty() && words.front() == "--folders";
    std::string out;
    for (const auto &name : names) out += (folders ? name : title(name)) + "\n";
    print(out.empty() ? "\n" : out);
    return 0;
}

int current_theme(const Words &) {
    auto name = read_file(current("theme.name"), 4096);
    print(name ? title(*name) : "Unknown\n");
    return 0;
}

int current_icons(const Words &words) {
    print_line(!words.empty() && words.front() == "--id" ? icon_set() : title(icon_set()));
    return 0;
}

int icon_palette(const Words &) {
    Table colors;
    bool raw = false;
    auto said = read_all(Fd(::dup(0)), 1U << 20U, "the palette");
    const std::string table = said.value_or(std::string());
    for (std::string_view line : lines(table)) {
        std::size_t tab = line.find('\t');
        std::string_view value = tab == std::string_view::npos ? std::string_view() : line.substr(tab + 1);
        raw = raw || line.starts_with("raw_");
        colors.insert_or_assign(std::string(line.substr(0, tab)), std::string(value.substr(0, value.find('\t'))));
    }
    std::string out;
    for (const auto &[name, value] : icon_roles(colors, raw)) out += name + "\t" + value + "\n";
    print(out);
    return 0;
}

int terminal_colors(const Words &words) {
    Palette palette = read_palette(words.empty() ? current("theme/colors.toml") : words.front());
    if (palette.found) print(terminal_sequences(palette));
    return 0;
}

int colors_from_alacritty(const Words &words) {
    if (words.empty() || words.front().empty()) { note("Usage: entropy-theme-colors-from-alacritty <theme-dir>"); return 1; }
    std::string from = words.front() + "/alacritty.toml", to = words.front() + "/colors.toml";
    if (is_file(to) || !is_file(from)) return 0;
    std::string made = from_alacritty(text_of(from, text_limit));
    if (made.empty()) { note("Warning: Cannot extract all normal colors from " + from + ", skipping generation"); return 0; }
    return ended(write_file(to, made));
}

int templates(const Words &words) {
    if (!words.empty() && words.front() == "--icons") {
        if (words.size() != 4) { note("Usage: entropy-theme-set-templates [--icons <theme-dir> <out-dir> <set-dir>]"); return 1; }
        Palette palette = palette_in(words[1]);
        return palette.found ? ended(draw_icon_templates(palette, words[3], words[2])) : 0;
    }
    std::string folder = current("next-theme");
    return ended(render_theme(folder, palette_in(folder)));
}

int glass(const Words &words) {
    if (!words.empty()) return ended(set_glass(words.front()));
    int theme = ended(set_glass(current("theme"))), gtk = ended(set_gtk_glass());
    return theme || gtk;
}

int icons(const Words &) {
    auto set = IconSet::draw(nullptr);
    if (!set) return ended(std::unexpected(set.error()));
    auto done = set->put();
    set = fail("done");         // lets go of the lock, which sweep_icons() takes
    sweep_icons();
    return ended(done);
}

int look(const Words &) { return ended(write_look()); }
int gnome(const Words &) {
    if (environment("DBUS_SESSION_BUS_ADDRESS").empty()) return 0;
    (void)ended(write_look());
    return ended(set_gnome(palette_in(current("theme"))));
}
int fill(const Words &words) {
    if (words.size() != 1) { note("Usage: entropy-theme stage FOLDER"); return 1; }
    return ended(fill_in(words.front(), palette_in(words.front())));
}

// The three that a person can point an app at our theme with.
int app(const Words &words, const std::string &name, const std::function<Result<>(bool)> &set) {
    const std::string usage = "Usage: entropy-theme-set-" + name + " [--activate]";
    bool activate = false;
    for (const auto &word : words) {
        if (word == "-h" || word == "--help") { print_line(usage); return 0; }
        if (word != "--activate") { note(usage); return 1; }
        activate = true;
    }
    return ended(set(activate));
}

struct Name {
    std::string_view script, word;      // entropy-..., and after `entropy-theme`
    std::function<int(const Words &)> run;
};
const std::vector<Name> &names() {
    static const std::vector<Name> all{
        {"entropy-theme-set", "set", [](const Words &w) { return set_theme(w.empty() ? "" : w.front(), wishes_around()); }},
        {"entropy-theme-refresh", "refresh", [](const Words &) { return refresh_theme(); }},
        {"entropy-theme-list", "list", list},
        {"entropy-theme-current", "current", current_theme},
        {"entropy-theme-bg-set", "wallpaper", [](const Words &w) { return set_wallpaper(w.empty() ? "" : w.front()); }},
        {"entropy-theme-bg-next", "next-wallpaper", [](const Words &) { return next_wallpaper(); }},
        {"entropy-theme-bg-current", "current-wallpaper", [](const Words &) { return print_wallpaper(); }},
        {"entropy-theme-color", "color", color},
        {"entropy-theme-icon-palette", "icon-palette", icon_palette},
        {"entropy-theme-osc", "terminal-colors", terminal_colors},
        {"entropy-theme-colors-from-alacritty", "from-alacritty", colors_from_alacritty},
        {"entropy-theme-set-templates", "templates", templates},
        {"entropy-theme-set-glass", "glass", glass},
        {"entropy-theme-set-icons", "icons", icons},
        {"entropy-icons-current", "current-icons", current_icons},
        {"", "programs", look},
        {"", "stage", fill},
        {"entropy-theme-set-gnome", "gnome", gnome},
        {"entropy-theme-set-qt", "qt", [](const Words &) { return ended(set_qt()); }},
        {"entropy-theme-set-claude", "claude", [](const Words &w) { return app(w, "claude", set_claude); }},
        {"entropy-theme-set-pi", "pi", [](const Words &w) { return app(w, "pi", set_pi); }},
        {"entropy-theme-set-fcitx5", "fcitx5", [](const Words &w) { return app(w, "fcitx5", [](bool activate) { return set_fcitx5(activate, Running()); }); }},
        {"", "discord", [](const Words &) { return ended(write_discord()); }},
        {"entropy-theme-set-foot", "foot", [](const Words &) { Terminals told; color_foot(Running(), palette_in(current("theme")), told); return 0; }},
        {"entropy-theme-set-tmux", "tmux", [](const Words &) { Terminals told; color_tmux(Running(), palette_in(current("theme")), told); return 0; }},
        {"entropy-restart-terminal", "terminals", [](const Words &) { reload_terminals(Running()); return 0; }},
        {"entropy-restart-btop", "btop", [](const Words &) { Running().signal("btop", SIGUSR2); return 0; }},
        {"entropy-restart-opencode", "opencode", [](const Words &) { Running().signal("opencode", SIGUSR2); return 0; }},
        {"entropy-restart-helix", "helix", [](const Words &) { Running().signal("helix", SIGUSR1); return 0; }},
    };
    return all;
}

constexpr std::string_view help = R"(entropy-theme - themes, wallpapers and icons

  entropy-theme set NAME              use a theme; the one in use again: its next wallpaper
  entropy-theme list [--folders]      the themes there are
  entropy-theme current               the one in use
  entropy-theme refresh               make its files again and tell every program
  entropy-theme wallpaper FILE        use this picture or video
  entropy-theme next-wallpaper        the next one of this theme
  entropy-theme color --all           every color of the palette by name; or: color NAME
)";

int main_of(std::span<char *> arguments) {
    Words words;
    for (const char *argument : arguments) words.emplace_back(argument);
    // The program's own name begins as the names it stands for do.
    auto a_script = [](std::string_view name) { return name.starts_with("entropy-") && name != "entropy-theme"; };
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    if (!a_script(called) && !words.empty() && a_script(base_name(words.front()))) {
        called = base_name(words.front());
        words.erase(words.begin());
    }
    bool script = a_script(called);
    if (!script) {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
    }
    if (!script && (called == "--help" || called == "-h" || called == "help")) { print(help); return 0; }
    if (home().empty() || !home().starts_with('/')) { note("entropy-theme: HOME is not set"); return 1; }
    auto at = std::ranges::find_if(names(), [&](const Name &n) { return (script ? n.script : n.word) == called; });
    if (at == names().end()) { note("entropy-theme: there is no \"" + called + "\"; entropy-theme --help lists what there is"); return 2; }
    return at->run(words);
}

}
}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)Fd(open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    // Names are sorted as the person's language does it. Everything else is the same in every language.
    std::setlocale(LC_COLLATE, "");
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);      // ignored by who started us, it would take away the exit codes of what we start
    try {
        int code = theme::main_of(std::span(arguments, static_cast<std::size_t>(count)));
        return std::fflush(stdout) || !theme::heard ? 1 : code;
    } catch (const std::exception &e) {
        theme::note("entropy-theme: " + std::string(e.what()));
        return 1;
    }
}
