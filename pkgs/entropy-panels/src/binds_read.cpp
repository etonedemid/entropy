// Author: etonedemid
#include "binds_read.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <entropy/text.hpp>
#include <format>
#include <set>

using namespace entropy;

namespace panels {
namespace {

constexpr std::size_t most_binds = 4000;

std::vector<std::string_view> split(std::string_view text, std::string_view at) {
    std::vector<std::string_view> out;
    for (;;) {
        const std::size_t end = text.find(at);
        out.push_back(text.substr(0, end));
        if (end == std::string_view::npos) return out;
        text.remove_prefix(end + at.size());
    }
}
// Columns as gawk counts them: letters, not bytes.
std::size_t letters(std::string_view text) {
    return static_cast<std::size_t>(std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & 0xc0U) != 0x80U; }));
}
bool in_order(std::string_view text, std::initializer_list<std::string_view> pieces) {
    std::size_t at = 0;
    for (std::string_view piece : pieces) {
        at = text.find(piece, at);
        if (at == text.npos) return false;
        at += piece.size();
    }
    return true;
}
std::string_view space_after(std::string_view s) { return trim_left(s); }

// -- the keymap

// "<NAME>" at the front; NAME of letters, digits and _.
std::string_view key_name(std::string_view &s) {
    if (!s.starts_with('<')) return {};
    std::size_t end = 1;
    while (end < s.size() && is_word(s[end])) ++end;
    if (end == 1 || end >= s.size() || s[end] != '>') return {};
    const std::string_view name = s.substr(1, end - 1);
    s.remove_prefix(end + 1);
    return name;
}
bool take(std::string_view &s, char c) {
    s = space_after(s);
    if (!s.starts_with(c)) return false;
    s.remove_prefix(1);
    s = space_after(s);
    return true;
}
std::string_view symbol_at(std::string_view s) { return s.substr(0, std::min(s.find_first_of(", ]"), s.size())); }

// -- the order of the menu

int priority(std::string_view line) {
    const auto has = [&](std::string_view w) { return line.contains(w); };
    auto browser_args = [&] {
        for (std::size_t at = 0; (at = line.find("Browser", at)) != line.npos; ++at)
            if (space_after(line.substr(at + 7)).starts_with('(')) return true;
        return false;
    };
    const bool shifted_browser = in_order(line, {"SUPER SHIFT", "+", "B", "→", "Browser"});
    int prio = 50;
    if (has("Keybindings")) prio = 0;
    if (has("Entropy menu")) prio = 1;
    if (has("Terminal")) prio = 2;
    if (has("Browser") && !browser_args() && !shifted_browser) prio = 3;
    if (has("File manager") && !has("File manager (cwd)")) prio = 4;
    constexpr std::array<std::pair<std::string_view, int>, 20> plain{{{"Launch apps", 5}, {"System menu", 6}, {"Theme menu", 7}, {"Full screen", 8}, {"Full width", 9},
        {"Close window", 10}, {"Close all windows", 11}, {"Lock system", 12}, {"Toggle window floating", 13}, {"Toggle window split", 14}, {"Pop window", 15},
        {"Universal", 16}, {"Clipboard", 17}, {"Audio controls", 18}, {"Bluetooth controls", 19}, {"Wifi controls", 20}, {"Emojis", 21}, {"Color picker", 22},
        {"Screenshot", 23}, {"Screenrecording", 24}}};
    for (const auto &[word, value] : plain)
        if (has(word)) prio = value;
    if (has("Tmux")) prio = 25;
    if (has("Herdr")) prio = 26;
    if (shifted_browser) prio = 27;
    if (has("File manager (cwd)")) prio = 28;
    for (std::string_view word : {"Switch", "Next", "Former", "Previous"})
        if (in_order(line, {word, "workspace"})) prio = 29;
    if (has("Move window to workspace")) prio = 30;
    if (has("Move window silently to workspace")) prio = 31;
    if (has("Swap window")) prio = 32;
    if (has("Focus")) prio = 33;
    if (line.ends_with("Move window")) prio = 34;
    if (has("Resize window")) prio = 35;
    if (has("Expand window")) prio = 36;
    if (has("Shrink window")) prio = 37;
    if (has("scratchpad") || has("Quake console")) prio = 38;
    constexpr std::array<std::pair<std::string_view, int>, 12> last{{{"notification", 39}, {"Toggle window transparency", 40}, {"Toggle workspace gaps", 41},
        {"Toggle nightlight", 42}, {"Toggle locking", 43}, {"group", 94}, {"Scroll active workspace", 95}, {"Cycle to", 96}, {"Reveal active", 97},
        {"Apple Display", 98}, {"XF86", 99}, {"Tmux keybindings", 100}}};
    for (const auto &[word, value] : last)
        if (has(word)) prio = value;
    if (has("Herdr keybindings")) prio = 101;
    return prio;
}
// sort's second field: from the end of the first one, blanks and all, to the end of the next word.
std::string second_field(std::string_view line) {
    auto blank = [](char c) { return c == ' ' || c == '\t'; };
    std::size_t at = 0;
    while (at < line.size() && blank(line[at])) ++at;
    while (at < line.size() && !blank(line[at])) ++at;
    std::size_t end = at;
    while (end < line.size() && blank(line[end])) ++end;
    while (end < line.size() && !blank(line[end])) ++end;
    return std::string(line.substr(at, end - at));
}

}

LuaBinds lua_binds(std::string_view scan) {
    LuaBinds out;
    for (std::string_view line : lines(scan)) {
        // `IFS=$'\t' read`: tabs that follow each other count as one.
        std::array<std::string_view, 5> field{};
        std::string_view rest = line;
        for (std::size_t i = 0; i < field.size(); ++i) {
            while (rest.starts_with('\t')) rest.remove_prefix(1);
            const std::size_t tab = i + 1 < field.size() ? rest.find('\t') : std::string_view::npos;
            field.at(i) = rest.substr(0, tab);
            rest.remove_prefix(tab == rest.npos ? rest.size() : tab);
        }
        while (field[4].ends_with('\t')) field[4].remove_suffix(1);
        if (field[0].empty() || field[1].empty() || field[2].empty() || out.runs.size() >= most_binds) continue;
        const std::string two = std::format("{},{}", field[0], field[1]);
        out.keys[two] = field[2];
        out.runs[std::format("{},{}", two, field[2])] = {std::string(field[3]), std::string(field[4])};
    }
    return out;
}

std::vector<std::string> bind_records(std::string_view binds, const LuaBinds &lua) {
    std::vector<std::string> out;
    std::map<std::string, std::string> f;
    bool seen = false;
    auto emit = [&] {
        if (!seen || out.size() >= most_binds) return;
        seen = false;
        const std::string modmask = f["modmask"], keycode = f["keycode"], description = f["description"];
        std::string key = f["key"], dispatcher = f["dispatcher"], arg = f["arg"];
        if (const std::size_t at = key.rfind(" + "); at != std::string::npos) key.erase(0, at + 3);
        if (key.empty() && keycode != "0") key = "code:" + keycode;
        if (key.empty() && !description.empty())
            if (auto found = lua.keys.find(modmask + "," + description); found != lua.keys.end()) key = found->second;
        const bool from_lua = dispatcher == "__lua" || (dispatcher.starts_with("HL.Dispatcher(") && dispatcher.ends_with(')')) || dispatcher.starts_with("function: 0x");
        if (from_lua) {
            const auto found = lua.runs.find(modmask + "," + description + "," + key);
            dispatcher = found == lua.runs.end() ? "" : found->second.first;
            arg = found == lua.runs.end() ? "" : found->second.second;
        }
        if (description.empty() && from_lua) return;
        if (key == "code:201") return;      // the Copilot key only doubles another
        constexpr std::array<std::pair<std::string_view, std::string_view>, 6> printed{{{"comma", "COMMA"}, {"grave", "~"}, {"period", "PERIOD"}, {"minus", "MINUS"}, {"equal", "EQUAL"}, {"slash", "SLASH"}}};
        for (const auto &[name, as] : printed)
            if (key == name) key = as;
        constexpr std::array<std::pair<std::string_view, std::string_view>, 16> modifiers{{{"0", ""}, {"1", "SHIFT"}, {"4", "CTRL"}, {"5", "SHIFT CTRL"}, {"8", "ALT"}, {"9", "SHIFT ALT"},
            {"12", "CTRL ALT"}, {"13", "SHIFT CTRL ALT"}, {"64", "SUPER"}, {"65", "SUPER SHIFT"}, {"68", "SUPER CTRL"}, {"69", "SUPER SHIFT CTRL"}, {"72", "SUPER ALT"},
            {"73", "SUPER SHIFT ALT"}, {"76", "SUPER CTRL ALT"}, {"77", "SUPER SHIFT CTRL ALT"}}};
        std::string held = modmask;
        for (const auto &[mask, text] : modifiers)
            if (modmask == mask) held = text;
        // (bash leaves the ~ in a pattern as it is, so this is what the script took out.)
        replace_all(arg, "~/.local/share/entropy/bin/", "");
        out.push_back(std::format("{}\x1f{}\x1f{}\x1f{}\x1f{}", held, key, description, dispatcher, arg));
    };
    for (std::string_view line : lines(binds)) {
        if (line.starts_with("bind")) {
            emit();
            seen = true;
            f.clear();
            continue;
        }
        if (!seen || !line.starts_with('\t')) continue;
        std::size_t end = 1;
        while (end < line.size() && is_lower(line[end])) ++end;
        if (end > 1 && line.substr(end).starts_with(": ")) f[std::string(line.substr(1, end - 1))] = line.substr(end + 2);
    }
    emit();
    out.emplace_back("SHIFT ALT\x1fL\x1f" "Copy URL from Web App\x1fsendshortcut\x1fSHIFT ALT,L,");
    out.emplace_back("SHIFT ALT\x1f" "D\x1f" "Download Video from Web App\x1fsendshortcut\x1fSHIFT ALT,D,");
    std::set<std::string> had;
    std::erase_if(out, [&](const std::string &record) { return !had.insert(record).second; });
    return out;
}

Keys keys_of(std::string_view keymap, std::string_view platform_names) {
    Keys out;
    for (std::string_view line : lines(platform_names)) {
        const auto parts = words(line);
        auto plain = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, is_word); };
        if (parts.size() == 2 && plain(parts[0]) && plain(parts[1]) && out.names.size() < most_binds) out.names[std::string(parts[0])] = parts[1];
    }
    constexpr std::array<std::pair<const char *, const char *>, 15> fallback{{{"10", "1"}, {"11", "2"}, {"12", "3"}, {"13", "4"}, {"14", "5"}, {"15", "6"}, {"16", "7"}, {"17", "8"},
        {"18", "9"}, {"19", "0"}, {"20", "MINUS"}, {"21", "EQUAL"}, {"59", "COMMA"}, {"60", "PERIOD"}, {"61", "SLASH"}}};
    for (const auto &[code, symbol] : fallback) out.codes[code] = symbol;
    std::map<std::string_view, std::string_view> code_of, symbol_of;
    bool in_codes = false, in_symbols = false;
    std::string_view open;
    for (std::string_view line : lines(keymap)) {
        if (line.contains("xkb_keycodes")) { in_codes = true, in_symbols = false; continue; }
        if (line.contains("xkb_symbols")) { in_symbols = true, in_codes = false; continue; }
        if (in_codes)
            for (std::size_t at = line.find('<'); at != line.npos; at = line.find('<', at + 1)) {
                std::string_view rest = line.substr(at);
                const std::string_view name = key_name(rest);
                if (name.empty() || !take(rest, '=')) continue;
                std::size_t end = 0;
                while (end < rest.size() && is_digit(rest[end])) ++end;
                const std::string_view code = rest.substr(0, end);
                rest = space_after(rest.substr(end));
                if (!code.empty() && rest.starts_with(';') && code_of.size() < most_binds) code_of[name] = code;
                break;
            }
        if (!in_symbols) continue;
        // key <NAME> { [ SYMBOL      or the block opens here and `symbols[...]= [ SYMBOL` comes later
        std::string_view opened, direct;
        for (std::size_t at = line.find("key"); at != line.npos && direct.empty(); at = line.find("key", at + 1)) {
            std::string_view rest = space_after(line.substr(at + 3));
            const std::string_view name = key_name(rest);
            if (name.empty() || !take(rest, '{')) continue;
            opened = name;
            if (take(rest, '[') && !symbol_at(rest).empty()) direct = symbol_at(rest), opened = name;
        }
        if (!direct.empty()) {
            if (symbol_of.size() < most_binds) symbol_of[opened] = direct;
            open = {};
        } else if (!opened.empty()) open = opened;
        else if (!open.empty())
            for (std::size_t at = line.find("symbols["); at != line.npos; at = line.find("symbols[", at + 1)) {
                std::string_view rest = line.substr(at + 8);
                const std::size_t close = rest.find(']');
                if (close == rest.npos) break;
                rest.remove_prefix(close + 1);
                if (!take(rest, '=') || !take(rest, '[') || symbol_at(rest).empty()) continue;
                if (symbol_of.size() < most_binds) symbol_of[open] = symbol_at(rest);
                open = {};
                break;
            }
    }
    for (const auto &[name, code] : code_of) {
        const auto symbol = symbol_of.find(name);
        if (symbol == symbol_of.end() || symbol->second == "NoSymbol") continue;
        std::string upper(symbol->second);
        for (char &c : upper) c = to_upper(c);
        out.codes[std::string(code)] = upper;
    }
    constexpr std::array<std::pair<std::string_view, std::string_view>, 24> printed{{{"GRAVE", "~"}, {"DEAD_GRAVE", "~"}, {"ASCIICIRCUM", "^"}, {"DEAD_CIRCUMFLEX", "^"}, {"ONEHALF", "½"},
        {"SECTION", "§"}, {"TWOSUPERIOR", "²"}, {"MASCULINE", "º"}, {"BAR", "|"}, {"PLUS", "+"}, {"ASTERISK", "*"}, {"PARENRIGHT", ")"}, {"DEAD_ACUTE", "´"}, {"EXCLAMDOWN", "¡"},
        {"GUILLEMOTLEFT", "«"}, {"SSHARP", "ß"}, {"IGRAVE", "Ì"}, {"UDIAERESIS", "Ü"}, {"OACUTE", "Ó"}, {"EXCLAM", "!"}}};
    for (auto &[code, symbol] : out.codes)
        for (const auto &[name, as] : printed)
            if (!name.empty() && symbol == name) symbol = as;
    return out;
}

void name_key(std::string &record, const Keys &keys) {
    for (const std::string_view kind : {"code:", "mouse:"}) {
        for (std::size_t at = record.find(kind); at != std::string::npos; at = record.find(kind, at + 1)) {
            std::size_t end = at + kind.size();
            while (end < record.size() && is_digit(record[end])) ++end;
            const std::string code = record.substr(at + kind.size(), end - at - kind.size());
            if (code.empty()) continue;
            std::string symbol;
            if (kind == "code:") {
                if (auto found = keys.codes.find(code); found != keys.codes.end()) symbol = found->second;
            } else symbol = code == "272" ? "LEFT MOUSE BUTTON" : code == "273" ? "RIGHT MOUSE BUTTON" : code == "274" ? "MIDDLE MOUSE BUTTON" : "";
            if (!symbol.empty()) record.replace(at, end - at, symbol);
            return;
        }
    }
    const std::size_t first = record.find('\x1f');
    if (first == std::string::npos) return;
    const std::size_t second = record.find('\x1f', first + 1);
    const std::size_t length = second == std::string::npos ? std::string::npos : second - first - 1;
    if (auto found = keys.names.find(record.substr(first + 1, length)); found != keys.names.end()) record.replace(first + 1, length, found->second);
}

std::vector<std::string> menu_lines(const std::vector<std::string> &records) {
    constexpr std::size_t column = 35;
    struct Entry {
        std::string chords, action, dispatcher, arg;
    };
    std::vector<Entry> entries;
    std::map<std::string, std::size_t> leads;
    for (const std::string &record : records) {
        const auto field = split(record, "\x1f");
        auto at = [&](std::size_t i) { return std::string(i < field.size() ? field[i] : std::string_view()); };
        std::string combo = at(0) + " + " + at(1);
        std::string_view c = combo;
        auto blank = [](char x) { return x == ' ' || x == '\t'; };
        while (!c.empty() && blank(c.front())) c.remove_prefix(1);
        if (c.starts_with('+')) c.remove_prefix(1);
        while (!c.empty() && blank(c.front())) c.remove_prefix(1);
        while (!c.empty() && blank(c.back())) c.remove_suffix(1);
        combo = std::string(c);
        std::string action = at(2);
        const std::string dispatcher = at(3), arg = at(4);
        if (action.empty()) {
            for (std::size_t i = 3; i < field.size(); ++i) action += std::string(field[i]) + (i + 1 < field.size() ? "," : "");
            if (action.ends_with(',')) action.pop_back();
            // gsub(/(^|,)[[:space:]]*exec[[:space:]]*,?/, "")
            std::string out;
            for (std::size_t i = 0; i < action.size();) {
                const std::size_t start = action[i] == ',' ? i + 1 : i;
                if (i == 0 || action[i] == ',') {
                    std::size_t j = start;
                    while (j < action.size() && is_space(action[j])) ++j;
                    if (action.compare(j, 4, "exec") == 0) {
                        j += 4;
                        while (j < action.size() && is_space(action[j])) ++j;
                        if (j < action.size() && action[j] == ',') ++j;
                        i = j;
                        continue;
                    }
                }
                out += action[i++];
            }
            // gsub(/(^|[[:space:]])uwsm(-app| app)[[:space:]]+--[[:space:]]+/, "")
            action.clear();
            for (std::size_t i = 0; i < out.size();) {
                if (i == 0 || is_space(out[i])) {
                    std::size_t j = is_space(out[i]) ? i + 1 : i;
                    if (out.compare(j, 8, "uwsm-app") == 0 || out.compare(j, 8, "uwsm app") == 0) {
                        j += 8;
                        std::size_t k = j;
                        while (k < out.size() && is_space(out[k])) ++k;
                        if (k > j && out.compare(k, 2, "--") == 0) {
                            std::size_t l = k + 2;
                            while (l < out.size() && is_space(out[l])) ++l;
                            if (l > k + 2) { i = l; continue; }
                        }
                    }
                }
                action += out[i++];
            }
            while (!action.empty() && blank(action.front())) action.erase(0, 1);
            while (!action.empty() && blank(action.back())) action.pop_back();
            std::string one;
            for (char x : combo)
                if (!blank(x)) one += x;
                else if (one.empty() || one.back() != ' ') one += ' ';
            combo = one;
        }
        if (action.empty()) continue;      // a key that says nothing and runs nothing has no row
        {
            const std::string key = action + '\x1c' + dispatcher + '\x1c' + arg;
            // Only these two have a second chord that is meant as another way to the same.
            if ((action == "Close window" || action == "Calculator") && !dispatcher.empty())
                if (auto found = leads.find(key); found != leads.end()) {
                    const std::string together = entries.at(found->second).chords + " / " + combo;
                    if (letters(together) <= column) { entries.at(found->second).chords = together; continue; }
                }
            leads[key] = entries.size();
        }
        entries.push_back({combo, action, dispatcher, arg});
    }
    struct Row {
        int priority;
        std::string key, whole, line;
    };
    std::vector<Row> rows;
    for (const Entry &e : entries) {
        std::string line = e.chords;
        if (const std::size_t width = letters(line); width < column) line.append(column - width, ' ');
        line += " → " + e.action + "\t" + e.dispatcher + "\t" + e.arg;
        // Alternative chords are only shown: what decides the order is the one in front.
        std::string judged = line.substr(0, line.find('\t'));
        if (const std::size_t slash = judged.find(" / "); slash != std::string::npos)
            if (const std::size_t arrow = judged.find("→", slash + 3); arrow != std::string::npos) judged.replace(slash, arrow + std::strlen("→") - slash, " →");
        const int prio = priority(judged);
        const std::string whole = std::to_string(prio) + "\t" + line;
        rows.push_back({prio, second_field(whole), whole, line});
    }
    auto order = [](const std::string &a, const std::string &b) { return std::strcoll(a.c_str(), b.c_str()); };
    std::ranges::sort(rows, [&](const Row &a, const Row &b) {
        if (a.priority != b.priority) return a.priority < b.priority;
        if (const int by = order(a.key, b.key)) return by < 0;
        if (const int by = order(a.whole, b.whole)) return by < 0;
        return a.whole < b.whole;
    });
    std::vector<std::string> out;
    for (Row &row : rows) out.push_back(std::move(row.line));
    return out;
}

std::string translated(const std::string &line, const Json &catalog) {
    const auto fields = split(line, "\t");
    const std::string first(fields.front());
    const std::size_t arrow = first.find(" → ");
    if (arrow == std::string::npos) return line;
    const std::string action = first.substr(arrow + std::strlen(" → "));
    std::vector<std::string> numbers;
    std::string pattern;
    for (std::size_t i = 0; i < action.size();) {
        if (!is_digit(action[i])) { pattern += action[i++]; continue; }
        std::size_t end = i;
        while (end < action.size() && is_digit(action[end])) ++end;
        const bool marked = i > 0 && action[i - 1] == '%';
        if (marked || numbers.size() >= 9) pattern += action.substr(i, end - i);
        else pattern += "%" + std::to_string(numbers.size() + 1);
        numbers.push_back(action.substr(i, end - i));
        i = end;
    }
    const Json *found = &catalog[action];
    if (!found->truthy() && !numbers.empty()) found = &catalog[pattern];
    if (!found->is_string() || found->text.empty()) return line;
    std::string shown = found->text;
    for (std::size_t i = 0; i < numbers.size(); ++i) replace_all(shown, "%" + std::to_string(i + 1), numbers[i]);
    std::string out = first.substr(0, arrow) + " → " + shown;
    for (std::size_t i = 1; i < fields.size(); ++i) (out += '\t') += fields[i];
    return out;
}

}
