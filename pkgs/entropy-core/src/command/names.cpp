// Author: etonedemid
// What the desktop's scripts say about themselves in their first lines: `entropy commands`, and the words that a script wants to be
// known by besides those in its file's name (docs/command.md).
#include "commands.hpp"
#include <entropy/json.hpp>

namespace command {
namespace {

constexpr std::string_view scripts = "/usr/bin/", family = "entropy-", mark = "entropy:";
constexpr int most_lines = 80;

std::string spaced(std::string_view text) { std::string out(text); std::ranges::replace(out, '-', ' '); return out; }
std::vector<std::string> parts(std::string_view text) {
    std::vector<std::string> out;
    for (auto part : text | std::views::split('|')) if (const auto word = trim(std::string_view(part)); !word.empty()) out.emplace_back(word);
    return out;
}

Known read(const std::string &file) {
    Known k;
    k.file = file;
    const std::string stem = file.substr(family.size());
    const std::size_t dash = stem.find('-');
    k.group = stem.substr(0, dash), k.name = dash == stem.npos ? "" : spaced(std::string_view(stem).substr(dash + 1));
    const auto text = read_file(std::string(scripts) + file, 1U << 16U);
    std::string_view rest = text ? std::string_view(*text) : std::string_view();
    std::string otherwise, ways;
    for (int i = 0; i < most_lines && !rest.empty(); ++i) {
        const std::string_view line = first_line(rest), said = trim(line);
        rest.remove_prefix(std::min(rest.size(), line.size() + 1));
        if (said.empty() || (!i && line.starts_with("#!"))) continue;
        if (!said.starts_with('#')) break;
        const std::string_view words = trim(said.substr(1));
        const std::size_t equals = words.find('=');
        if (!words.starts_with(mark) || equals == words.npos) {
            if (otherwise.empty() && !words.starts_with(mark)) otherwise = words;
            continue;
        }
        const std::string_view key = words.substr(mark.size(), equals - mark.size());
        const std::string value(words.substr(equals + 1));
        if (key == "group") k.group = value;
        else if (key == "name") k.name = value;
        else if (key == "summary") k.summary = value;
        else if (key == "args") k.arguments = value;
        else if (key == "subcommand") (ways += ways.empty() ? "" : " | ") += value.substr(0, value.find(" — "));
        else if (key == "examples") k.examples = parts(value);
        else if (key == "alias" || key == "aliases") k.aliases = parts(value);
        else if (key == "requires-sudo") k.root = value == "true";
        else if (key == "hidden") k.hidden = value == "true";
    }
    if (k.summary.empty()) k.summary = otherwise.empty() ? "Run the " + spaced(stem) + " command" : otherwise;
    if (k.arguments.empty()) k.arguments = ways;
    k.route = "entropy " + k.group + (k.name.empty() ? "" : " " + k.name);
    return k;
}

}

// The programs of ours that stand behind the scripts have names of the same kind, as links to where they lie. They are no commands.
bool is_program(const std::string &path) { return link_text(path).starts_with("../lib/entropy/"); }

std::vector<Known> known_scripts() {
    std::vector<Known> out;
    for (const Entry &e : entries(std::string(scripts))) {
        const std::string path = std::string(scripts) + e.name;
        if (e.name.size() > family.size() && e.name.starts_with(family) && is_file(path) && !::access(path.c_str(), X_OK) && !is_program(path)) out.push_back(read(e.name));
    }
    std::ranges::sort(out, {}, [](const Known &k) { return std::tie(k.route, k.file); });
    return out;
}

int tell_scripts(Screen &screen, const std::vector<std::string> &words) {
    bool all = false, json = false;
    for (const auto &word : words) {
        if (word == "--all") all = true;
        else if (word == "--json") json = true;
        else return screen.complain("entropy commands takes no '" + clean(word) + "'", "entropy commands [--all] [--json]", 2);
    }
    std::vector<Known> found = known_scripts();
    if (!all) std::erase_if(found, [](const Known &k) { return k.hidden; });
    if (json) {
        const auto list = [](const std::vector<std::string> &texts) { Json out = Json::array(); for (const auto &t : texts) out.push(t); return out; };
        Json listed = Json::array(), out = Json::object();
        for (const Known &k : found) {
            Json one = Json::object();
            one.set("route", k.route), one.set("binary", k.file), one.set("group", k.group), one.set("name", k.name), one.set("summary", k.summary);
            one.set("requires_sudo", k.root), one.set("hidden", k.hidden), one.set("args", k.arguments), one.set("examples", list(k.examples)), one.set("aliases", list(k.aliases));
            listed.push(std::move(one));
        }
        out.set("ok", true), out.set("commands", std::move(listed));
        screen.line(out.dump(false, true));
        return screen.show(0);
    }
    std::size_t wide = 0;
    for (const Known &k : found) wide = std::max(wide, k.route.size());
    wide = std::min<std::size_t>(wide, 48);
    for (const Known &k : found) if (is_plain(k.route) && is_plain(k.summary)) screen.line(std::string(Screen::pad) + screen.pale(k.route + std::string(wide - std::min(wide, k.route.size()), ' ')) + "  " + k.summary);
    return screen.show(0);
}

}
