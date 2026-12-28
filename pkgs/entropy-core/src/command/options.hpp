// Author: etonedemid
// Options by the lines of a usage that start with one: "  -y, --yes", "      --to ID". The same rules as options() in entropy/ui.py.
#pragma once
#include "texts.hpp"
#include <algorithm>
#include <map>

namespace command {

constexpr bool is_flag_letter(char c) { return is_word(c) || c == '-'; }

struct Flag {
    std::string_view line, brief, name, value, text;    // "-y", "yes", "" or "ID", and what it does
};
// The option a line of a usage starts with, or nothing. LINE is from a usage: it looks into it.
constexpr std::optional<Flag> flag_in(std::string_view line) {
    std::string_view rest = line.substr(std::min(line.find_first_not_of(' '), line.size()));
    if (rest.size() == line.size()) return std::nullopt;
    const std::string_view start = rest;
    auto take = [&](std::size_t n) {
        std::string_view out = rest.substr(0, n);
        rest.remove_prefix(out.size());
        return out;
    };
    Flag out;
    if (rest.size() > 4 && rest[0] == '-' && is_word(rest[1]) && rest.substr(2, 2) == ", ") {
        out.brief = take(2);
        take(2);
    }
    if (!rest.starts_with("--")) return std::nullopt;
    take(2);
    std::size_t n = 0;
    while (n < rest.size() && is_flag_letter(rest[n])) ++n;
    if (!n) return std::nullopt;
    out.name = take(n);
    if (rest.size() > 1 && rest[0] == ' ' && is_upper(rest[1])) {
        take(1);
        for (n = 0; n < rest.size() && is_upper(rest[n]);) ++n;
        out.value = take(n);
    }
    if (!rest.empty() && !rest.starts_with("  ")) return std::nullopt;
    out.line = start.substr(0, start.size() - rest.size());
    out.text = trim(rest);
    return out;
}

// The word a line of a usage starts with, and what can follow it: "add NAME...".
constexpr std::optional<Row> word_in(std::string_view line) {
    const std::size_t from = line.find_first_not_of(' ');
    if (!from || from == line.npos || !is_lower(line[from])) return std::nullopt;
    const std::string_view start = line.substr(from);
    std::size_t at = 0;
    while (at < start.size() && is_lower(start[at])) ++at;
    while (at < start.size() && start[at] == ' ') {
        std::size_t to = at + 1;
        const bool open = to < start.size() && start[to] == '[';
        to += open;
        const std::size_t letters = to;
        while (to < start.size() && (is_upper(start[to]) || start[to] == '.')) ++to;
        if (to == letters) break;
        at = to + (to < start.size() && start[to] == ']');
    }
    if (!start.substr(at).starts_with("  ")) return std::nullopt;
    return Row{start.substr(0, at), trim(start.substr(at))};
}

struct Options {
    std::map<std::string, std::string, std::less<>> found;
    std::vector<std::string> rest;
    bool help = false;          // asked for before anything was wrong: it is all that happens then
    [[nodiscard]] bool has(std::string_view name) const { return found.contains(name); }
};

// Nothing when one is unknown or lacks its value: Python says so.
inline std::optional<Options> options(std::string_view usage, const std::vector<std::string> &words) {
    std::vector<Flag> known;
    for (std::string_view line : lines(usage)) if (auto flag = flag_in(line)) known.push_back(*flag);
    Options out;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words[i];
        if (word == "--") {
            for (++i; i < words.size(); ++i) out.rest.push_back(words[i]);
            break;
        }
        if (!word.starts_with('-') || word == "-") { out.rest.push_back(word); continue; }
        const std::string_view text = word;
        const std::size_t equals = text.find('=');
        const std::string_view flag = text.substr(0, equals);
        if (flag == "-h" || flag == "--help") { out.help = true; return out; }
        auto it = std::ranges::find_if(known, [&](const Flag &f) { return f.brief == flag || (flag.starts_with("--") && f.name == flag.substr(2)); });
        if (it == known.end() || (equals != text.npos && it->value.empty())) return std::nullopt;
        if (it->value.empty()) out.found.insert_or_assign(std::string(it->name), "");
        else if (equals != text.npos) out.found.insert_or_assign(std::string(it->name), std::string(text.substr(equals + 1)));
        else if (++i < words.size()) out.found.insert_or_assign(std::string(it->name), words[i]);
        else return std::nullopt;
    }
    return out;
}

}
