// Author: etonedemid
// Which terminal, browser and editor the person has chosen. The menu asks each time it opens. To choose another one is rare and
// installs what is missing: that goes to the scripts.
#include "chosen.hpp"
#include "keys.hpp"
#include "pass.hpp"

using namespace entropy;

namespace keys {

std::vector<std::string> config_folders() { return split(or_else("XDG_CONFIG_HOME", in_home(".config")) + ":" + or_else("XDG_CONFIG_DIRS", "/etc/xdg"), ':'); }
std::vector<std::string> data_folders() { return split(or_else("XDG_DATA_HOME", in_home(".local/share")) + ":" + or_else("XDG_DATA_DIRS", "/usr/local/share:/usr/share"), ':'); }
std::vector<std::string> desktops() {
    auto out = split(lower(environment("XDG_CURRENT_DESKTOP")), ':');
    std::erase(out, "");
    return out;
}
std::string_view without_return(std::string_view line) {
    if (line.ends_with('\r')) line.remove_suffix(1);
    return line;
}

std::optional<std::string> default_http(std::string_view list) {
    bool inside = false;
    for (std::string_view line : lines(list)) {
        line = without_return(line);
        constexpr std::string_view section = "[Default Applications]", key = "x-scheme-handler/http=";
        if (line.starts_with(section) && line.find_first_not_of(" \t", section.size()) == std::string_view::npos) inside = true;
        else if (line.starts_with('[')) inside = false;
        else if (inside && line.starts_with(key)) return std::string(line.substr(key.size()));
    }
    return std::nullopt;
}

namespace {

// The desktop's word for the terminal behind a desktop entry.
std::string_view terminal_of(std::string_view entry) {
    if (entry == "Alacritty.desktop") return "alacritty";
    if (entry == "foot.desktop") return "foot";
    if (entry == "com.mitchellh.ghostty.desktop") return "ghostty";
    if (entry == "kitty.desktop") return "kitty";
    return {};
}

bool own_ways() { return !environment("XTE_EXECARG_COMPAT").empty() || !environment("XTE_DEBUG").empty() || !environment("XTE_CACHE_ENABLED").empty(); }

// The list as the script wrote it: one terminal, one that is there, and nothing that only xdg-terminal-exec understands.
std::string listed_terminal() {
    std::string folder = or_else("XDG_CONFIG_HOME", in_home(".config")) + "/";
    for (const auto &desktop : desktops())
        if (exists(folder + desktop + "-xdg-terminals.list")) return {};
    const auto list = read_file(folder + "xdg-terminals.list", text_limit);
    if (!list) return {};
    std::string_view terminal;
    for (std::string_view line : lines(*list)) {
        line = trim_left(without_return(line));
        if (line.empty() || line.starts_with('#')) continue;
        if (line.starts_with('/') || line.starts_with('+') || line.starts_with('-')) return {};
        if (terminal.empty() && (terminal = terminal_of(line)).empty()) return {};
    }
    return terminal.empty() || program(std::string(terminal)).empty() ? std::string() : std::string(terminal);
}

bool newer(const timespec &a, const timespec &b) { return std::pair(a.tv_sec, a.tv_nsec) > std::pair(b.tv_sec, b.tv_nsec); }

// xdg-terminal-exec takes 20 ms to say the same thing each time. Its answer stays in the cache together with what it came from: every
// list it would read, and the folders of desktop entries. An entry that was edited in place does not change its folder's time, so
// each one is compared with the cache as well.
std::string asked_terminal() {
    std::string cache = or_else("XDG_CACHE_HOME", in_home(".cache")) + "/entropy/default-terminal", now;
    if (!own_ways()) {
        const auto data = data_folders(), config = config_folders();
        std::vector<std::string> names{"xdg-terminals.list"}, sources;
        for (const auto &desktop : desktops()) names.push_back(desktop + "-xdg-terminals.list");
        for (const auto &name : names) {
            for (const auto &folder : config) sources.push_back(folder + "/" + name);
            for (const auto &folder : data) sources.push_back(folder + "/xdg-terminal-exec/" + name);
        }
        for (const auto &folder : data) sources.push_back(folder + "/applications");
        now = environment("XDG_CURRENT_DESKTOP") + "\n";
        for (const auto &source : sources)
            if (auto is = status(source)) {
                std::string part = std::to_string(is->st_mtim.tv_nsec);
                now += source + " " + std::to_string(is->st_mtim.tv_sec) + "." + std::string(9 - std::min<std::size_t>(part.size(), 9), '0') + part + " "
                    + std::to_string(is->st_size) + " " + std::to_string(is->st_ino) + "\n";
            }
        const std::string kept = text_of(cache, text_limit);
        if (auto made = status(cache); made && kept.starts_with(now)) {
            std::string_view answer = trim(std::string_view(kept).substr(now.size()));
            auto edited = [&](const std::string &folder) {
                auto open = open_folder(folder + "/applications");
                if (!open) return false;
                const auto all = entries(*open).value_or(std::vector<Entry>());
                return std::ranges::any_of(all, [&](const Entry &entry) {
                    if (!entry.name.ends_with(".desktop") || entry.name.starts_with('.')) return false;
                    auto is = status_at(open->get(), entry.name);
                    return is && newer(is->st_mtim, made->st_mtim);
                });
            };
            if (answer.contains(".desktop") && !answer.contains('\n') && std::ranges::none_of(data, edited)) return std::string(answer);
        }
    }
    std::string answer = said_by({"xdg-terminal-exec", "--print-id"}).value_or(std::string());
    if (!now.empty() && answer.contains(".desktop") && !answer.contains('\n') && make_folders(std::string(folder_of(cache)))) (void)write_file(cache, now + answer + "\n");
    return answer;
}

// The command of the first entry of this name, the one that the launchers read, still leads to a program.
bool installed(const std::string &entry, const std::vector<std::string> &data) {
    for (const auto &folder : data) {
        const auto text = read_file(folder + "/applications/" + entry, text_limit);
        if (!text) continue;
        for (std::string_view line : lines(*text)) {
            constexpr std::string_view key = "Exec=";
            if (!line.starts_with(key)) continue;
            line = without_return(line).substr(key.size());
            return !found(std::string(line.substr(0, line.find(' ')))).empty();
        }
        return false;
    }
    return false;
}

// entropy-browser.desktop only hands links on to the desktop's launcher, so the browser is whatever is listed behind it.
std::string listed_browser() {
    const auto data = data_folders();
    auto folders = config_folders();
    for (const auto &folder : data) folders.push_back(folder + "/applications");
    auto names = desktops();
    for (auto &name : names) name += "-";
    names.emplace_back();
    for (const auto &folder : folders)
        for (const auto &name : names) {
            const auto list = read_file(folder + "/" + name + "mimeapps.list", text_limit);
            const auto wish = list ? default_http(*list) : std::nullopt;
            if (!wish) continue;
            for (const auto &entry : split(*wish, ';'))
                if (!entry.empty() && entry != "entropy-browser.desktop" && installed(entry, data)) return entry;
        }
    return {};
}

// Choosing one installs what is missing: entropy-moves does that.
int choose(const std::string &name, Words words) { return become(with({"/usr/bin/entropy-moves", "entropy-" + name}, words)); }

}

int default_terminal(Words words) {
    if (!words.empty()) return choose("default-terminal", words);
    std::string terminal = own_ways() ? std::string() : listed_terminal();
    if (terminal.empty()) {
        std::string entry = asked_terminal();
        entry.resize(std::min(entry.find(':'), entry.size()));
        std::string_view known = terminal_of(entry);
        terminal = known.empty() ? entry : std::string(known);
    }
    print_line(terminal);
    return 0;
}

int default_browser_entry(Words words) {
    std::string entry = listed_browser();
    if (entry.empty()) return become_script("cmd-default-browser", words);     // it asks xdg-settings and xdg-mime
    print_line(entry);
    return 0;
}

int default_browser(Words words) {
    if (!words.empty()) return choose("default-browser", words);
    std::string entry = listed_browser();
    if (entry.empty()) entry = said_by({script_file("cmd-default-browser")}).value_or(std::string());
    using Pair = std::pair<std::string_view, std::string_view>;
    for (auto [file, name] : {Pair{"chromium.desktop", "chromium"}, Pair{"google-chrome.desktop", "chrome"}, Pair{"brave-browser.desktop", "brave"}, Pair{"brave-origin.desktop", "brave-origin"},
             Pair{"microsoft-edge.desktop", "edge"}, Pair{"firefox.desktop", "firefox"}, Pair{"zen.desktop", "zen"}, Pair{"org.ladybird.Ladybird.desktop", "ladybird"}})
        if (entry == file) { print_line(std::string(name)); return 0; }
    print_line(entry);
    return 0;
}

int default_editor(Words words) {
    if (!words.empty()) return choose("default-editor", words);
    const std::string text = text_of(state("defaults/editor"), text_limit);
    std::string editor(trim(first_line(text)));
    if (editor == "sublime_text") editor = "subl";      // sublime-text-4 calls it that; an older choice has the old name
    print_line(editor.empty() ? "code" : editor);
    return 0;
}

}
