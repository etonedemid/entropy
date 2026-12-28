// Author: etonedemid
// entropy-menu-keybindings: the list for the menu, kept in a file until something that it is made of changes, and running a line of it.
#include "binds_read.hpp"
#include "panels.hpp"
#include <clocale>
#include <entropy/md5.hpp>
#include <thread>

using namespace entropy;

namespace panels {
namespace {

constexpr std::string_view key_names_file = "/usr/share/entropy-platform/key-names";
constexpr std::string_view scanner = "/usr/lib/entropy/panels/binds.lua";

std::string hypr(const std::string &request) { return hyprland_ask(request, std::chrono::seconds(10)).value_or(std::string()); }

// The leading layout or variant. Only names XKB could know pass, since they go onto a command line.
std::string leading(const std::string &option) {
    const auto answer = Json::parse(hypr("j/getoption input:" + option));
    std::string value = answer && (*answer)["str"].is_string() ? (*answer)["str"].text : std::string();
    value = value.substr(0, value.find(','));
    return std::ranges::all_of(value, [](char c) { return is_word(c) || c == '-'; }) && value.size() < 64 ? value : std::string();
}

std::string language() { return said({"entropy-language"}); }

struct Made {
    std::vector<std::string> lines;
    bool from_hyprland = false;     // false: the fixed ones alone, which are never kept
};
Made make(const std::string &lang) {
    // A settings file that the stand-in cannot satisfy must not leave a lua behind: its time has a limit, and -E keeps LUA_INIT out.
    const auto scan = ask({"lua", "-E", std::string(scanner)}, std::chrono::seconds(10));
    auto records = bind_records(hypr("binds"), lua_binds(scan ? scan->text : std::string()));
    Made out{.lines = {}, .from_hyprland = records.size() > 2};
    const std::string layout = leading("kb_layout"), variant = leading("kb_variant");
    List compile{"xkbcli", "compile-keymap"};
    if (!layout.empty()) compile.insert(compile.end(), {"--layout", layout});
    if (!layout.empty() && !variant.empty()) compile.insert(compile.end(), {"--variant", variant});
    const auto keymap = ask(std::move(compile));
    const Keys keys = keys_of(keymap ? keymap->text : std::string(), text_of(std::string(key_names_file), text_limit));
    for (auto &record : records) name_key(record, keys);
    out.lines = menu_lines(records);
    if (!lang.empty() && lang != "en") {
        const std::string file = desktop_folder() + "/default/i18n/" + lang + "/keybindings.json";
        if (const auto catalog = Json::parse(text_of(file, text_limit)); catalog && catalog->is_object())
            for (auto &line : out.lines) line = translated(line, *catalog);
    }
    return out;
}

void lua_files(const std::string &folder, int depth, std::vector<std::string> &out) {
    if (depth > 8 || out.size() > 2000) return;
    for (const auto &entry : entries(folder, 4096)) {
        if (entry.name.starts_with('.')) continue;
        const std::string path = folder + "/" + entry.name;
        if (entry.name.ends_with(".lua") && is_file(path)) out.push_back(path);
        if (entry.type == DT_DIR) lua_files(path, depth + 1, out);
    }
}
// What the list is made of.
std::string cache_key(const std::string &lang) {
    std::string all = "cpp1\n" + lang + "\n";
    if (!lang.empty()) all += text_of(desktop_folder() + "/default/i18n/" + lang + "/keybindings.json", text_limit);
    all += text_of(std::string(key_names_file), text_limit);
    // Hyprland tells a Lua bind only by a number, so the settings are part of it too.
    std::vector<std::string> files;
    lua_files(in_home(".config/hypr"), 0, files);
    files.push_back(desktop_folder() + "/default/hypr/bindings.lua");
    lua_files(desktop_folder() + "/default/hypr/bindings", 0, files);
    std::ranges::sort(files);
    for (const auto &file : files)
        if (is_file(file)) all += "lua:" + file + "\n" + text_of(file, text_limit);
    all += hypr("[[BATCH]]j/getoption input:kb_layout ; j/getoption input:kb_variant ; devices ; binds");
    return md5(all);
}

std::string records() {
    const std::string lang = language(), folder = env_or("XDG_CACHE_HOME", in_home(".cache")) + "/entropy";
    const std::string name = "keybindings-" + cache_key(lang) + ".records", file = folder + "/" + name;
    if (std::string had = text_of(file, text_limit); !had.empty()) return had;
    const Made made = make(lang);
    std::string out;
    for (const auto &line : made.lines) (out += line) += '\n';
    if (made.from_hyprland && make_folders(folder) && write_file(file, out))
        for (const auto &entry : entries(folder))
            if (entry.name != name && entry.name.starts_with("keybindings-") && entry.name.ends_with(".records")) ::unlink((folder + "/" + entry.name).c_str());
    return out;
}
std::string first_columns(std::string_view all) {
    std::string out;
    for (std::string_view line : lines(all)) (out += line.substr(0, line.find('\t'))) += '\n';
    return out;
}

// -- running a line

std::string lua_string(std::string_view value) {
    std::string out;
    Json::quote(out, value, false);
    return out;
}
// What hyprctl printed for this dispatch, and whether it went: "ok" or nothing.
bool expression(const std::string &lua) {
    const auto answer = hyprland_ask("/dispatch " + lua, std::chrono::seconds(10));
    if (!answer || (!answer->empty() && *answer != "ok" && *answer != "ok\n")) return false;
    if (!answer->empty()) print_line("ok");
    return true;
}
int dispatched(const std::string &rest) {
    const auto answer = hyprland_ask("/dispatch " + rest, std::chrono::seconds(10));
    if (!answer) { note(answer.error().text); return 1; }
    std::string text = *answer;
    if (!text.ends_with('\n')) text += '\n';
    print(text);
    return 0;
}
int dispatch(const std::string &dispatcher, const std::string &arg) {
    if (arg.empty() && (dispatcher == "exec" || dispatcher == "sendshortcut" || dispatcher == "lua")) return 1;
    if (dispatcher == "exec") {
        return expression("hl.dsp.exec_cmd(" + lua_string(arg) + ")") ? 0 : dispatched("exec " + arg);
    }
    if (dispatcher == "sendshortcut") {
        std::vector<std::string> part;
        for (std::string_view rest = arg; part.size() < 3;) {
            const std::size_t comma = rest.find(',');
            part.emplace_back(trim(rest.substr(0, comma)));
            if (comma == rest.npos) break;
            rest.remove_prefix(comma + 1);
        }
        part.resize(3);
        const std::string window = part[2].empty() ? "activewindow" : part[2];
        auto state = [&](const char *way) {
            return "hl.dsp.send_key_state({ mods = " + lua_string(part[0]) + ", key = " + lua_string(part[1]) + ", state = \"" + way + "\", window = " + lua_string(window) + " })";
        };
        if (!part[1].empty() && expression(state("down"))) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            return expression(state("up")) ? 0 : 1;
        }
        return dispatched("sendshortcut " + arg);
    }
    if (dispatcher == "lua") return dispatched(arg);
    if (dispatcher.empty()) return 1;
    return dispatched(arg.empty() ? dispatcher : dispatcher + " " + arg);
}

}

int keybindings(Words words) {
    (void)std::setlocale(LC_COLLATE, "");       // the order within a group is the language's, as sort's
    const std::string how = words.empty() ? "" : words.front();
    if (how == "--print" || how == "-p") { print(first_columns(records())); return 0; }
    if (how == "--records") { print(records()); return 0; }
    if (how == "--dispatch") return dispatch(words.size() > 1 ? words[1] : "", words.size() > 2 ? words[2] : "");
    if (const auto shown = ask({"entropy-shell", "shell", "toggle", "entropy.menu", R"({"mode":"keybindings"})"}); shown && shown->code == 0) return 0;
    const std::string all = records();
    const auto picked = entropy::run({.words = {"entropy-menu-select", phrase("keybindings.title"), "--", "--width", "800", "--height", "500"}, .time = std::chrono::hours(1),
                                      .input = first_columns(all), .answer = true, .complain = true});
    if (!picked) return 1;
    std::string_view selection = picked->text;
    while (selection.ends_with('\n')) selection.remove_suffix(1);
    if (selection.empty()) return 0;
    for (std::string_view line : lines(all)) {
        const std::size_t one = line.find('\t'), two = one == line.npos ? one : line.find('\t', one + 1);
        if (line.substr(0, one) != selection) continue;
        return dispatch(one == line.npos ? "" : std::string(line.substr(one + 1, two == line.npos ? line.npos : two - one - 1)),
                        two == line.npos ? "" : std::string(line.substr(two + 1)));
    }
    return 1;
}

}
