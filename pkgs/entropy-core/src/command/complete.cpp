// Author: etonedemid
// `entropy --complete WORDS... TYPED`: what can stand where TYPED is, a word and what it means in each line. The files for fish and
// bash only ask this, so that the words are in one place. Exit status 3: the name of a file goes there.
#include "commands.hpp"
#include <set>

namespace command {
namespace {

constexpr int a_file = 3;

void offer(Screen &screen, std::string_view word, std::string_view text = {}) {
    if (is_plain(word) && is_plain(text)) screen.line(std::string(word) + (text.empty() ? "" : "\t" + std::string(text)));
}

void first_words(Screen &screen) {
    for (const auto &[name, text] : commands) offer(screen, name, text);
    std::set<std::string_view> seen;
    for (const auto &[name, text] : desktop_words)
        if (const auto word = name.substr(0, name.find(' ')); seen.insert(word).second) offer(screen, word, text);
}

int of_list(Screen &screen, const std::string &script) {
    Asked asked({"/usr/bin/" + script}, std::chrono::seconds(3), variable("ENTROPY_PATH") ? std::vector<std::string>() : std::vector<std::string>{"ENTROPY_PATH=/usr/share/entropy/desktop"});
    const std::string said = asked.hear().text;
    for (std::string_view line : lines(said)) if (!trim(line).empty()) offer(screen, trim(line));
    return 0;
}

int points(Screen &screen, std::string_view scope = {}) {
    for (const Point &p : every()) if (scope.empty() || p.scope == scope) offer(screen, p.id, when(p.time) + "  " + clean(p.reason));
    return 0;
}

int of_command(Screen &screen, const std::vector<std::string> &words, bool flag) {
    const std::string &name = words.front(), &last = words.back();
    const std::string_view usage = usage_of(name);
    for (std::string_view line : lines(usage)) {
        const auto option = flag_in(line);
        if (option && words.size() > 1 && last == "--" + std::string(option->name) && !option->value.empty())
            return option->value == "DIR" ? a_file : option->name == "to" ? points(screen) : 0;
        if (option && flag) offer(screen, "--" + std::string(option->name), option->text);
    }
    if (flag) return 0;
    // The words that are no options: the first says what is done, the rest to what.
    std::vector<std::string> plain;
    for (const auto &word : words | std::views::drop(1)) if (!word.starts_with('-')) plain.push_back(word);
    if (plain.empty()) {
        std::set<std::string_view> seen;
        for (std::string_view line : lines(usage))
            if (auto row = word_in(line)) if (const auto word = row->name.substr(0, row->name.find(' ')); seen.insert(word).second) offer(screen, word, row->text);
    }
    if (name == "boot" && (plain.empty() || (plain.size() == 1 && plain[0] == "default"))) {
        for (const auto &[word, text] : boot_names) if (plain.empty() || word != "firmware") offer(screen, word, text);
    } else if (name == "kit" && !plain.empty() && plain[0] != "list") {
        for (const auto &[word, text] : kit_names()) if (std::ranges::find(plain, word) == plain.end()) offer(screen, word, text);
    } else if (name == "reverse" && !plain.empty()) {
        if (plain[0] == "folder" || plain[0] == "file") return plain.size() == 1 ? a_file : 0;
        if (plain[0] == "changes" && plain.size() == 2) return a_file;
        if (plain.size() == 1 && plain[0] == "system") return points(screen, "system");
        if (plain.size() == 1 && (plain[0] == "changes" || plain[0] == "pin" || plain[0] == "unpin" || plain[0] == "forget")) return points(screen);
    }
    return 0;
}

int of_desktop(Screen &screen, std::vector<std::string> words) {
    const std::string first = words[0], all = joined(words, " ");
    if (all == "wallpaper set") return a_file;
    if (all == "theme set" || all == "font set") return of_list(screen, "entropy-" + first + "-list");
    if (first == "gaps" || (words.size() > 1 && (words[1] == "set" || first == "night"))) return 0;
    auto each = [&](std::initializer_list<std::string_view> names) { for (auto name : names) offer(screen, name); };
    if (all == "night") each({"off", "on", "status"});
    if (all == "bar") each({"on", "off"});
    if (all == "shot") each({"region", "window", "fullscreen", "smart"});
    if (first == "shot") each({"copy", "save"});
    if (first == "night" || first == "shot") return 0;
    if (first == "wallpaper") words.erase(words.begin()), words.insert(words.begin(), {"theme", "bg"});
    std::set<std::string> next;
    for (const auto &name : names_after(words)) next.insert(name.substr(0, name.find('-')));
    for (const auto &name : next) offer(screen, name);
    return 0;
}

}

int complete(Screen &screen, const std::vector<std::string> &typed) {
    std::vector<std::string> words = typed;
    const bool flag = !words.empty() && words.back().starts_with('-');
    if (!words.empty()) words.pop_back();
    if (words.empty() || (words.size() == 1 && words[0] == "help")) {
        if (!flag) first_words(screen);
        return screen.show(0);
    }
    if (words[0] == "help") return screen.show(0);
    return screen.show(is_command(words[0]) ? of_command(screen, words, flag) : flag ? 0 : of_desktop(screen, words));
}

}
