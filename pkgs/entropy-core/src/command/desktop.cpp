// Author: etonedemid
// The help, and every word that is none of our commands: it goes to the desktop's own script of that name (docs/command.md).
#include "commands.hpp"
#include <ranges>
#include <set>

namespace command {
namespace {

constexpr std::string_view scripts = "/usr/bin/";

// Can WORD be a part of a script's name?
bool is_part(std::string_view word) {
    return std::ranges::any_of(word, [](char c) { return c != '-'; }) && std::ranges::all_of(word, [](char c) { return is_digit(c) || is_lower(c) || c == '-'; });
}

struct Script {
    std::string path, name;
    std::vector<std::string> arguments;
};
// The longest name that the words spell wins: "theme set X" runs entropy-theme-set X.
std::optional<Script> script_for(std::vector<std::string> words) {
    if (words.empty()) return std::nullopt;
    const std::string first = words[0];
    const std::string second = words.size() > 1 ? words[1] : "";
    auto now = [&](std::initializer_list<const char *> name) {
        words.erase(words.begin());
        words.insert(words.begin(), name.begin(), name.end());
    };
    auto rename = [&](std::initializer_list<std::pair<std::string_view, const char *>> names) {
        for (std::size_t i = 1; i < words.size(); ++i)
            for (auto [from, to] : names) if (words[i] == from) { words[i] = to; break; }
    };
    if (first == "wallpaper") now({"theme", "bg"});
    else if (first == "bar" && (words.size() == 1 || second == "on" || second == "off" || second == "toggle")) now({"toggle", "bar"});
    else if (first == "night") rename({{"on", "--on"}, {"off", "--off"}, {"status", "--status"}}), now({"toggle", "nightlight"});
    else if (first == "shot") rename({{"window", "windows"}}), now({"capture", "screenshot"});
    else if (first == "gaps") now({"hyprland", "window", "gaps", "toggle"});
    else if (first == "logout" || first == "reboot" || first == "shutdown") words.insert(words.begin(), "system");
    std::size_t plain = 0;
    while (plain < words.size() && is_part(words[plain])) ++plain;
    // What follows is a name, even of a theme called like a part of theme-set.
    if (words.size() > 1 && words[1] == "set" && (words[0] == "theme" || words[0] == "font")) plain = std::min<std::size_t>(plain, 2);
    for (std::size_t n = plain; n > 0; --n) {
        std::string name = "entropy";
        for (std::size_t i = 0; i < n; ++i) name += "-" + words[i];
        std::string path = std::string(scripts) + name;
        if (!is_file(path) || ::access(path.c_str(), X_OK) || is_program(path)) continue;
        words.erase(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(n));
        return Script{std::move(path), std::move(name), std::move(words)};
    }
    return std::nullopt;
}

// By other words than those in a file's name: "screenshot" is entropy-capture-screenshot. The longest wins here too.
std::optional<Script> script_known_as(std::vector<std::string> words) {
    std::optional<Script> best;
    std::size_t most = 0;
    for (const Known &k : known_scripts()) {
        std::vector<std::string> names = k.aliases;
        names.push_back(k.route);
        for (const std::string &name : names) for (std::size_t n = words.size(); n > most; --n)
            if (name == "entropy " + joined({words.begin(), words.begin() + static_cast<std::ptrdiff_t>(n)}, " ")) { best = Script{std::string(scripts) + k.file, k.file, {}}, most = n; break; }
    }
    if (best) best->arguments.assign(words.begin() + static_cast<std::ptrdiff_t>(most), words.end());
    return best;
}

// What a script says about itself in its first lines. One that does not know --help would just run.
int explain(Screen &screen, const Script &found, const std::vector<std::string> &typed) {
    const auto text = read_file(found.path);
    if (!text) hand_over();
    std::map<std::string_view, std::string_view> said;
    std::string_view rest = *text;
    for (int i = 0; i < 30 && !rest.empty(); ++i) {
        std::string_view line = first_line(rest);
        // Python reads 1000 letters of a line at a time, and each part counts as one.
        if (!is_text(line) || line.contains('\r') || line.size() > 990) hand_over();
        rest.remove_prefix(std::min(rest.size(), line.size() + 1));
        constexpr std::string_view start = "# entropy:";
        const std::size_t equals = line.find('=');
        if (line.starts_with(start) && equals != line.npos) said.try_emplace(line.substr(start.size(), equals - start.size()), line.substr(equals + 1));
    }
    auto of = [&](std::string_view key, std::string_view otherwise) {
        auto it = said.find(key);
        return std::string(it == said.end() ? otherwise : it->second);
    };
    const std::string first = "entropy " + joined(typed, " ") + " " + of("args", "");
    if (!is_plain(first)) hand_over();
    std::string summary = of("summary", "a script of the desktop without a description");
    replace_all(summary, "the Entropy ", "the ");
    screen.line(trim(first));
    screen.line(summary);
    return screen.show(0);
}

// The scripts find their files through ENTROPY_PATH, which only the desktop's session sets.
std::vector<std::string> surroundings() {
    return variable("ENTROPY_PATH") ? std::vector<std::string>() : std::vector<std::string>{"ENTROPY_PATH=/usr/share/entropy/desktop"};
}

std::string answer_of(const char *name) {
    Asked asked({std::string(scripts) + name}, std::chrono::seconds(10), surroundings());
    std::string said = asked.hear().text;
    if (!is_plain(said)) hand_over();
    return said;
}

int themes(Screen &screen) {
    const std::string listed = answer_of("entropy-theme-list");
    const std::string name = text_of(home() + "/.local/state/entropy/current/theme.name", 1U << 16U);
    if (!is_ascii(name) || !is_plain(name) || name.size() > 200) hand_over();
    const std::string_view on = trim(name);
    std::vector<std::string> lines_;
    for (std::string_view line : lines(listed)) if (!line.empty()) lines_.push_back(clean(line));
    if (lines_.empty()) hand_over();
    screen.head("themes");
    for (const std::string &line : lines_) {
        if (!is_ascii(line)) hand_over();
        std::string folder = lower(line);
        std::ranges::replace(folder, ' ', '-');
        screen.line(std::string(Screen::pad) + (folder == on ? screen.pale(line) + "  " + screen.dim("on") : line));
    }
    screen.keys({{"entropy theme set NAME", "changes it"}, {"entropy wallpaper next", "the next picture"}});
    return screen.show(0);
}

int wallpaper(Screen &screen) {
    const std::string on = answer_of("entropy-theme-bg-current");
    const std::string name = clean(trim(on));
    screen.line(std::string(Screen::pad) + screen.pale(name.empty() ? "unknown" : name));
    screen.keys({{"entropy wallpaper next", "the next picture of this theme"}, {"entropy wallpaper set FILE", "a picture of your own"}});
    return screen.show(0);
}

// Python gives letters more meaning than ASCII to a console that has no language set, and what it starts inherits that.
void coerce_language() {
    if (!variable("LC_ALL").value_or("").empty()) return;
    std::string now = variable("LC_CTYPE").value_or("");
    if (now.empty()) now = variable("LANG").value_or("");
    if (now.empty() || now == "C" || now == "POSIX") ::setenv("LC_CTYPE", "C.UTF-8", 1);
}

}

std::vector<std::string> names_after(const std::vector<std::string> &words) {
    if (words.empty() || !std::ranges::all_of(words, [](std::string_view w) {
            return std::ranges::any_of(w, [](char c) { return c != '-'; }) && std::ranges::all_of(w, [](char c) { return is_digit(c) || is_lower(c) || is_upper(c) || c == '-'; });
        })) return {};
    const std::string prefix = "entropy-" + joined(words, "-") + "-";
    std::set<std::string> found;
    for (const Entry &e : entries(std::string(scripts))) if (e.name.starts_with(prefix) && !is_program(std::string(scripts) + e.name)) found.insert(e.name.substr(prefix.size()));
    return {found.begin(), found.end()};
}

int help(Screen &screen) {
    screen.title("entropy", "order is temporary");
    auto part = [&](std::string_view head, std::span<const Row> rows, std::size_t wide) {
        screen.line();
        screen.head(head);
        for (const auto &[name, text] : rows) screen.line(std::string(Screen::pad) + screen.pale(std::string(name) + std::string(wide - std::min(wide, name.size()), ' ')) + std::string(text));
    };
    part("commands", commands, 9);
    part("the desktop", desktop_words, 16);
    screen.keys({{"entropy COMMAND --help", "explains one of them"}, {"entropy", "alone shows the status"}});
    return screen.show(0);
}

int help_of(Screen &screen, std::string_view usage) {
    const auto all = lines(usage);
    screen.head(screen.pale(all.front()));
    for (std::string_view line : all | std::views::drop(1)) {
        std::string_view name;
        if (auto flag = flag_in(line); flag && !flag->text.empty()) name = flag->line;
        else if (auto word = word_in(line)) name = word->name;
        const std::size_t at = line.find_first_not_of(' ');
        screen.line(name.empty() ? std::string(line) : std::string(line.substr(0, at)) + screen.pale(name) + std::string(line.substr(at + name.size())));
    }
    return screen.show(0);
}

int desktop(Screen &screen, std::vector<std::string> words) {
    auto asks = [](const std::string &word) { return word == "-h" || word == "--help"; };
    const bool helping = std::ranges::any_of(words, asks);
    std::erase_if(words, asks);
    if (words.empty()) return help(screen);
    if (words.size() == 1 && (words[0] == "theme" || words[0] == "wallpaper")) {
        if (!helping) return words[0] == "theme" ? themes(screen) : wallpaper(screen);
        std::vector<std::pair<std::string, std::string>> rows;
        for (const auto &[name, text] : desktop_words) if (name.substr(0, name.find(' ')) == words[0]) rows.emplace_back("entropy " + std::string(name), text);
        if (words[0] == "wallpaper") rows.emplace_back("entropy wallpaper set FILE", "a picture of your own");
        screen.keys(rows);
        return screen.show(0);
    }
    if (words[0] == "commands" && !helping) return tell_scripts(screen, {words.begin() + 1, words.end()});
    auto found = script_for(words);
    if (!found) found = script_known_as(words);
    if (found) {
        if (helping) {
            words.resize(words.size() - std::min(words.size(), found->arguments.size()));
            return explain(screen, *found, words);
        }
        for (const std::string &more : surroundings()) ::setenv("ENTROPY_PATH", more.substr(more.find('=') + 1).c_str(), 1);
        coerce_language();
        std::signal(SIGPIPE, SIG_DFL);
        std::signal(SIGXFSZ, SIG_DFL);
        found->arguments.insert(found->arguments.begin(), found->name);
        (void)become(found->path, found->arguments);
        hand_over();
    }
    if (const auto more = names_after(words); !more.empty()) {
        screen.line("entropy " + joined(words, " ") + "  " + screen.dim(joined(more, " | ")));
        return screen.show(0);
    }
    return screen.complain("there is no command '" + clean(joined(words, " ")) + "'", "entropy help lists them", 1);
}

}
