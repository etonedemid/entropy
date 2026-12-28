// Author: etonedemid
#include "rewrite.hpp"
#include "words.hpp"
#include <algorithm>

namespace home {
using namespace entropy;
namespace {

struct Names { std::string_view plain, capital, loud, share; };
constexpr Names old_names{"omarchy", "Omarchy", "OMARCHY", "/usr/share/omarchy"}, new_names{"entropy", "Entropy", "ENTROPY", "/usr/share/entropy/desktop"};

// What a word outside of a path may be made of.
constexpr bool in_name(char c) { return is_word(c) || c == '-' || c == '.' || c == '@' || c == '+'; }
constexpr bool in_path(char c) { return in_name(c) || c == '/' || c == ',' || c == '%'; }
constexpr char first(std::string_view s) { return s.empty() ? '\0' : s.front(); }
constexpr char last(std::string_view s) { return s.empty() ? '\0' : s.back(); }
template <class Test> std::string_view run_of(std::string_view s, Test test) {
    std::size_t n = 0;
    while (n < s.size() && test(s[n])) ++n;
    return s.substr(0, n);
}
std::string_view without_end(std::string_view s, std::string_view ends) {
    while (!s.empty() && ends.contains(s.back())) s.remove_suffix(1);
    return s;
}
bool blank(std::string_view name) { return name.empty() || name.contains('/') || name.size() > 200; }

// One line and one find in it. AT is where the old name begins.
class Line {
    std::string_view line;
    Kind kind;
    const World &world;
    const Names &from, &to;
    bool same;                          // the find is left on purpose: nothing to tell about it

    struct Change { std::size_t length; std::string text; };
    using Found = std::optional<Change>;
    [[nodiscard]] Found name() const { return Change{from.plain.size(), std::string(to.plain)}; }
    [[nodiscard]] Found name_and(std::string_view rest) const { return Change{from.plain.size() + rest.size(), std::string(to.plain) + std::string(rest)}; }
    Found keep() { same = true; return std::nullopt; }

    // `~/.config/omarchy`, "${XDG_STATE_HOME:-$HOME/.local/state}/omarchy" and the like. FOLDER is what the state's folder is told by.
    [[nodiscard]] static bool home_folder(std::string_view before, bool &state) {
        state = before.ends_with(".local/state/") || before.ends_with("XDG_STATE_HOME/") || before.ends_with("XDG_STATE_HOME}/");
        if (state) return true;
        for (std::string_view one : {".config/", ".local/share/", ".cache/", "XDG_CONFIG_HOME/", "XDG_DATA_HOME/", "XDG_CACHE_HOME/", "XDG_CONFIG_HOME}/", "XDG_DATA_HOME}/", "XDG_CACHE_HOME}/"})
            if (before.ends_with(one)) return true;
        if (!before.ends_with("}/")) return false;
        std::size_t at = before.rfind("${XDG_");
        if (at == std::string_view::npos) return false;
        std::string_view inside = before.substr(at);
        if (std::ranges::count(inside, '}') != 1 || !inside.contains("_HOME:-")) return false;
        state = inside.contains("XDG_STATE_HOME");
        return true;
    }
    Found path(std::string_view before, std::string_view after) {
        const bool ends = !in_name(first(after)) || (first(after) == '.' && !is_word(first(after.substr(1))));
        bool state = false;
        if (ends && home_folder(before, state)) {
            std::string_view tail = first(after) == '/' ? after.substr(1) : std::string_view(), top = run_of(tail, in_name);
            if (world.backward() && !theirs(state ? ".local/state" : before.contains("config") || before.contains("CONFIG") ? ".config" : "", top)) return keep();
            const std::string_view folder = world.backward() ? "window-sizes" : "windows";
            if (state && top == folder) return Change{from.plain.size() + 1 + top.size(), std::string(to.plain) + (world.backward() ? "/windows" : "/window-sizes")};
            return name();
        }
        std::string_view system(from.share);
        const std::string_view root = system.substr(0, system.find(from.plain));    // "/usr/share/"
        if (before.ends_with(root)) {
            std::string_view behind = system.substr(root.size() + from.plain.size());   // "", or "/desktop"
            if (!after.starts_with(behind)) return keep();
            std::string_view tail = run_of(after.substr(behind.size()), [](char c) { return in_path(c) && c != ','; });
            std::string mapped(without_end(tail, ".%"));
            const std::size_t length = from.plain.size() + behind.size() + mapped.size();
            replace_all(mapped, from.plain, to.plain);
            std::string_view more = after.substr(length - from.plain.size());
            // Followed by a * or a $NAME: its folder is what can be looked for.
            std::string look = std::string(to.share) + mapped;
            if (!more.empty() && std::string_view("*$?{[").contains(more.front())) look = std::string(folder_of(look));
            if (!first(tail) && first(more) != '\0' && !std::string_view("\"' \t:;)}]>").contains(first(more))) return std::nullopt;
            if (!world.has(look)) return std::nullopt;
            return Change{length, std::string(to.share).substr(root.size()) + mapped};
        }
        if (ends && (before.ends_with("/usr/bin/") || before.ends_with("fcitx5/themes/") || before.ends_with("skills/"))) return name();
        return std::nullopt;
    }
    Found dashed(std::string_view before, std::string_view after) {
        // omarchy-(bar|dock): every one of them has to be known.
        if (after.starts_with("-(")) {
            std::string_view group = after.substr(2, after.find(')') == std::string_view::npos ? 0 : after.find(')') - 2);
            for (std::string_view rest = group; !rest.empty();) {
                std::string_view one = rest.substr(0, rest.find('|'));
                rest.remove_prefix(std::min(rest.size(), one.size() + 1));
                if (!words::in(words::layers, one)) return std::nullopt;
            }
            return group.empty() ? std::nullopt : name();
        }
        std::string_view rest = without_end(run_of(after.substr(1), in_name), ".-+@"), bare = rest.substr(0, rest.find('.'));
        if (rest.empty()) return std::nullopt;
        if (kind == Kind::extension) return name();
        if (last(before) == '.') return std::nullopt;
        if (words::in(words::foreign, bare) || rest.starts_with("agent-local-") || rest.starts_with("speedtest-")) return keep();
        if (auto now = new_name(std::string(from.plain) + "-" + std::string(rest), world); !now.empty()) return Change{from.plain.size() + 1 + rest.size(), std::move(now)};
        if (words::in(words::layers, rest) || (rest == "system" && before.contains("theme"))) return name_and(after.substr(0, 1 + rest.size()));
        if (rest == "update" && !world.backward()) return Change{from.plain.size() + 1 + rest.size(), "entropy update"};
        return std::nullopt;
    }
    Found dotted(std::string_view before, std::string_view after) {
        std::string_view id = run_of(after.substr(1), [](char c) { return is_word(c) || c == '-'; });
        if (id.empty()) return std::nullopt;
        std::string_view token = before.substr(std::min(before.size(), before.find_last_of(" \t\"'<(`") + 1));
        if (token.contains("://") || id == "org" || id == "com") return keep();
        if (words::in(words::endings, id) && !words::in(words::plugins, id)) return before.ends_with("themes/") || before.ends_with("hypr/") ? name() : std::nullopt;
        if (is_word(last(before)) || last(before) == '-' || last(before) == '.' || last(before) == '/') return std::nullopt;
        // Two of ours had the same name: entropy.agents is the panel of running agents, and was before.
        if (id == "agents") return world.backward() ? keep() : Found(Change{from.plain.size() + 1 + id.size(), "entropy.usage"});
        if (id == "usage" && world.backward()) return Change{from.plain.size() + 1 + id.size(), "omarchy.agents"};
        if (words::in(words::plugins, id)) return name();
        return std::nullopt;
    }
    Found plain(std::string_view before, std::string_view after) {
        const char prev = last(before), next = first(after);
        // org.omarchy.terminal, and with \\. or %. in a rule for windows
        std::string_view owner = without_end(before, "\\%.");
        if (prev == '.' && owner.ends_with("org") && !is_word(last(owner.substr(0, owner.size() - 3)))) {
            std::string_view rest = after.substr(std::min(after.size(), run_of(after, [](char c) { return c == '\\' || c == '%'; }).size()));
            return rest.starts_with(".screensaver") ? keep() : name();
        }
        if (prev == '.' && owner.ends_with("com")) return keep();
        if (kind == Kind::extension) return next == '-' ? name() : std::nullopt;
        if (before.ends_with("default.hypr.") && !in_name(next)) return name();
        if (before.ends_with("custom:") && !in_name(next)) return name();
        if (prev == '/') {
            if (auto found = path(before, after); found || same) return found;
            if (next == '.' && !before.ends_with("themes/")) return std::nullopt;
        }
        if (is_word(prev) || prev == '-' ) {
            // 50-omarchy-language and the like
            std::size_t start = before.size();
            while (start && in_name(before[start - 1])) --start;
            std::string file = std::string(before.substr(start)) + std::string(from.plain) + std::string(run_of(after, in_name));
            if (auto now = new_name(file, world); !now.empty() && now.starts_with(before.substr(start))) return Change{file.size() - (before.size() - start), now.substr(before.size() - start)};
            return std::nullopt;
        }
        if (next == '_') {
            std::string_view rest = run_of(after, is_word);
            return words::in(words::lua, rest.substr(1)) ? name() : std::nullopt;
        }
        if (next == '-') return dashed(before, after);
        if (next == '.' && is_word(first(after.substr(1)))) return dotted(before, after);
        if (next == ':') return words::in(words::metadata, run_of(after.substr(1), is_word)) ? name() : std::nullopt;
        if (is_upper(next)) return words::in(words::qml, run_of(after, is_word)) ? name() : std::nullopt;
        if (is_word(next) || prev == '.' || prev == '/' || prev == '@') return std::nullopt;
        if (kind == Kind::plugin && prev == '"' && after.starts_with("\":")) return name();
        if (kind == Kind::theme) {
            std::string_view key = trim(before);
            key = trim(without_end(key, "\"'"));
            if (key.ends_with('=') && lower(key).contains("theme")) return name();
        }
        // `omarchy theme set`
        if (next == ' ' && (!prev || is_space(prev) || std::string_view("\"'`(;&|=,").contains(prev)))
            if (std::string_view word = run_of(after.substr(1), [](char c) { return is_word(c) || c == '-'; }); world.word(word)) return name();
        return std::nullopt;
    }
    [[nodiscard]] Found capital(std::string_view before, std::string_view after) const {
        const Change change{from.capital.size(), std::string(to.capital)};
        if (kind == Kind::extension || (before.ends_with("X-") && first(after) == '-') || after.starts_with("TranscodeNautilus")) return change;
        if (before.ends_with("ownedBy") && !is_word(first(after))) return change;
        if (kind == Kind::editor && first(after) == '"' && last(before) == '"') {
            std::string_view key = trim(before.substr(0, before.size() - 1));
            if (key.ends_with(':') && trim(key.substr(0, key.size() - 1)).ends_with("\"workbench.colorTheme\"")) return change;
        }
        return std::nullopt;
    }
    [[nodiscard]] Found loud(std::string_view before, std::string_view after) const {
        if (first(after) != '_' || is_word(last(before))) return std::nullopt;
        return words::in(words::environment, run_of(after.substr(1), is_word)) ? Found(Change{from.loud.size(), std::string(to.loud)}) : std::nullopt;
    }
    // Where the comment begins, if there is one.
    [[nodiscard]] std::size_t comment() const {
        const std::string_view mark = kind == Kind::lua ? "--" : kind == Kind::json || kind == Kind::editor || kind == Kind::plugin ? "//" : "#";
        char quote = '\0';
        for (std::size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (quote) { if (c == '\\') ++i; else if (c == quote) quote = '\0'; }
            else if (c == '"' || c == '\'') quote = c;
            else if (line.substr(i).starts_with(mark) && (i == 0 || is_space(line[i - 1]))) return i;
        }
        return line.size();
    }
public:
    Line(std::string_view text, Kind what, const World &has) : line(text), kind(what), world(has), from(has.backward() ? new_names : old_names), to(has.backward() ? old_names : new_names), same(false) {}

    // The line as it has to be, or nothing.
    std::optional<std::string> turned(std::vector<std::string> &left) {
        if (!world.backward()) {
            const std::string_view whole = trim(line);
            if (whole == words::absent_keys.first) return std::string(words::absent_keys.second);
            const std::size_t at = whole.contains(from.capital) ? words::delivered.find(whole) : std::string_view::npos;
            if (at != std::string_view::npos && words::delivered[at - 1] == '\n' && words::delivered.substr(at + whole.size()).starts_with('\n')) {
                std::string out(line);
                replace_all(out, from.capital, to.capital);
                replace_all(out, from.loud, to.loud);
                return out;
            }
        }
        std::string out;
        std::size_t done = 0, note = std::string_view::npos;
        for (std::size_t at = 0; at + from.plain.size() <= line.size();) {
            const std::string_view here = line.substr(at, from.plain.size());
            const bool low = here == from.plain, high = here == from.capital, all = here == from.loud;
            if (!low && !high && !all) { ++at; continue; }
            const std::string_view before = line.substr(0, at), after = line.substr(at + here.size());
            same = false;
            Found found = low ? plain(before, after) : high ? capital(before, after) : loud(before, after);
            if (found) {
                (out += line.substr(done, at - done)) += found->text;
                done = at += found->length;
                continue;
            }
            // In the other direction most of what is found was never called otherwise.
            if (note == std::string_view::npos) note = comment();
            if (!same && !world.backward() && at < note) {
                std::size_t start = at, end = at + here.size();
                while (start && in_name(line[start - 1])) --start;
                while (end < line.size() && in_name(line[end])) ++end;
                left.emplace_back(line.substr(start, std::min<std::size_t>(end - start, 80)));
            }
            at += here.size();
        }
        if (!done) return std::nullopt;
        return out += line.substr(done);
    }
};
}

// The page of the menu that has a row today: setup.mine is settings.mine.
static std::string row_of_today(std::string_view id) {
    for (std::string_view page = id;; page = page.substr(0, page.rfind('.'))) {
        for (std::string_view rest = words::pages; !rest.empty();) {
            const auto next = [&] { std::string_view word = run_of(rest, [](char c) { return !is_space(c); }); rest = trim(rest.substr(word.size())); return word; };
            const std::string_view old = next(), now = next();
            if (old == page) return std::string(now) + std::string(id.substr(page.size()));
        }
        if (!page.contains('.')) return std::string(id);
    }
}
// The rows' names in a line of that file: "setup.mine": {"parent": "setup"}
static std::optional<std::string> menu_line(std::string_view line) {
    if (trim(line).starts_with("//")) return std::nullopt;
    std::string out;
    std::string_view key;
    std::size_t done = 0;
    for (std::size_t at = line.find('"'); at != std::string_view::npos;) {
        std::size_t end = at + 1;
        while (end < line.size() && line[end] != '"') end += line[end] == '\\' ? 2 : 1;
        if (end >= line.size()) break;
        const std::string_view word = line.substr(at + 1, end - at - 1), before = trim(line.substr(0, at)), after = trim(line.substr(end + 1));
        const bool is_key = after.starts_with(':');
        const char value = is_key ? first(trim(after.substr(1))) : '\0';
        if ((is_key && (before.empty() || before == "{") && (value == '{' || value == 'n' || !value)) || (!is_key && (key == "parent" || key == "target" || key == "alt")))
            if (std::string now = row_of_today(word); now != word) {
                (out += line.substr(done, at + 1 - done)) += now;
                done = end;
            }
        key = is_key ? word : std::string_view();
        at = line.find('"', end + 1);
    }
    if (!done) return std::nullopt;
    return out += line.substr(done);
}

bool World::has(const std::string &path) const {
    auto at = known.find(path);
    if (at == known.end()) at = known.emplace(path, status(root + path, false).has_value()).first;
    return at->second;
}
bool World::any(std::string_view name, std::initializer_list<std::string_view> folders) const {
    return !blank(name) && std::ranges::any_of(folders, [&](std::string_view folder) { return has(std::string(folder) + std::string(name)); });
}
bool World::word(std::string_view name) const {
    if (name.empty()) return false;
    if (!back && words::in("status doctor update reverse boot kit login gpu theme wallpaper night", name)) return true;
    const std::string start = std::string(back ? "omarchy-" : "entropy-") + std::string(name), key = " " + start;
    auto at = known.find(key);
    if (at == known.end()) {
        bool found = command(start);
        if (!found)
            for (const auto &entry : entries(root + "/usr/bin")) if (entry.name.starts_with(start + "-")) { found = true; break; }
        at = known.emplace(key, found).first;
    }
    return at->second;
}
bool World::thing(std::string_view name) const {
    if (blank(name)) return false;
    if (command(name)) return true;
    for (std::string_view ending : {".service", ".timer", ".socket", ".path", ".target"})
        if (name.ends_with(ending)) return any(name, {"/usr/lib/systemd/user/", "/usr/lib/systemd/system/", "/etc/systemd/user/", "/etc/systemd/system/"});
    const auto launcher = [&](std::string_view one) { return any(one, {"/usr/share/applications/", "/etc/skel/.local/share/applications/"}); };
    if (name.ends_with(".desktop")) return launcher(name);
    if (any(name, {"/usr/share/entropy/desktop/default/agents/skills/", "/usr/share/omarchy/default/agents/skills/"})) return true;
    std::string_view icon = name;
    for (std::string_view ending : {".svg", ".png"}) if (icon.ends_with(ending)) icon.remove_suffix(ending.size());
    if (launcher(std::string(icon) + ".desktop")) return true;
    for (std::string_view folder : {"/usr/share/icons/hicolor/scalable/apps/", "/usr/share/icons/hicolor/256x256/apps/", "/usr/share/icons/hicolor/symbolic/apps/"})
        if (any(std::string(icon) + ".svg", {folder}) || any(std::string(icon) + ".png", {folder})) return true;
    return any(std::string(icon) + ".svg.tpl", {"/usr/share/entropy/desktop/icons/entropy/", "/usr/share/omarchy/icons/entropy/", "/usr/share/entropy/desktop/icons/omarchy/", "/usr/share/omarchy/icons/omarchy/"});
}

std::string new_name(std::string_view name, const World &world) {
    const Names &from = world.backward() ? new_names : old_names, &to = world.backward() ? old_names : new_names;
    // Files the desktop writes into a home, by what they are called there.
    constexpr std::array<std::string_view, 9> written{"50-omarchy-language", "51-omarchy-region", "omarchy-firefox-wayland.conf", "omarchy-usb-authorization.service",
        "10-omarchy-high-memory.conf", "omarchy-speaker-tuning.conf", "90-omarchy-speaker-tuning.conf", "50-omarchy-input-method.conf", "omarchy-menu.jsonc"};
    for (std::string_view one : written) {
        std::string ours(one);
        replace_all(ours, old_names.plain, new_names.plain);
        if (name == (world.backward() ? std::string_view(ours) : one)) return world.backward() ? std::string(one) : ours;
    }
    if (!name.starts_with(from.plain) || name.size() <= from.plain.size() || name[from.plain.size()] != '-') return {};
    std::string now = std::string(to.plain) + std::string(name.substr(from.plain.size()));
    // A launcher for one agent is written into the home, and has its icon from the theme.
    std::string_view rest = std::string_view(now).substr(to.plain.size());
    if (rest.starts_with("-agent-local")) return {};
    if (rest.starts_with("-agent-") && rest.ends_with(".desktop") && !world.thing(name)) return now;
    return world.thing(now) && !world.thing(name) ? now : std::string();
}

std::string new_path(std::string_view path, const World &world) {
    const Names &from = world.backward() ? new_names : old_names;
    if (!path.contains(from.plain)) return {};
    std::vector<std::string> left;
    auto out = Line(path, Kind::text, world).turned(left);
    return out && left.empty() ? *out : std::string();
}

bool ours(std::string_view folder, std::string_view entry) {
    return words::in(folder == ".config" ? words::our_config : folder == ".local/state" ? words::our_state : std::string_view(), entry);
}
bool theirs(std::string_view folder, std::string_view entry) {
    if (entry.empty()) return folder.empty();
    return words::in(folder == ".config" ? words::their_config : folder == ".local/state" ? words::their_state : std::string_view(), entry) || entry.starts_with("omarchy") || entry.starts_with("entropy-");
}

Rewritten rewrite(std::string_view text, Kind kind, const World &world) {
    Rewritten out;
    out.text.reserve(text.size() + 64);
    const Names &from = world.backward() ? new_names : old_names;
    std::size_t number = 0;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        ++number;
        std::optional<std::string> now;
        // Minified files have lines without end: nothing that a person wrote.
        if (line.size() <= 20000 && (line.contains(from.plain) || line.contains(from.capital) || line.contains(from.loud))) {
            std::vector<std::string> left;
            now = Line(line, kind, world).turned(left);
            for (auto &word : left) out.left.push_back({number, std::move(word)});
        }
        if (kind == Kind::menu)
            if (auto rows = menu_line(now ? std::string_view(*now) : line)) now = std::move(rows);
        if (now) out.text += *now, ++out.lines;
        else out.text += line;
        if (end == std::string_view::npos) break;
        out.text += '\n';
        text.remove_prefix(end + 1);
    }
    return out;
}

Pairs pairs(std::string_view was, std::string_view now) {
    Pairs out;
    const auto a = lines(was), b = lines(now);
    if (a.size() != b.size()) return out;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i]) out.emplace(b[i], a[i]);
    return out;
}

}
