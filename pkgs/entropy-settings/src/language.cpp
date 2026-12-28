// Author: etonedemid
// entropy-language: the desktop's language, and the session's locale that follows it.
#include "common.hpp"
#include <entropy/json.hpp>
#include <algorithm>

namespace settings {
namespace {

std::string registry_path() {
    std::string set = environment("ENTROPY_LOCALES_JSON");
    return set.empty() ? entropy_path() + "/default/i18n/locales.json" : set;
}
std::string language_file() {
    std::string set = environment("ENTROPY_LANGUAGE_FILE");
    return set.empty() ? config_home() + "/entropy/language" : set;
}
std::string session_env() { return config_home() + "/uwsm/env.d/50-entropy-language"; }
Json registry() {
    auto read = Json::parse(text_of(registry_path(), small_file));
    return read && read->is_object() ? std::move(*read) : Json::object();
}
std::string field(const Json &all, const std::string &code, std::string_view name) {
    const Json &value = all[code][name];
    return value.type == Json::Null ? std::string() : value.str();
}
// What goes into a line of shell and of Lua.
bool plain_locale(std::string_view locale) {
    return !locale.empty() && std::ranges::all_of(locale, [](char c) { return is_word(c) || c == '.' || c == '@' || c == '-'; });
}
std::string now(const Json &all) {
    const std::string text = text_of(language_file(), 4096);
    std::string code;
    for (char c : first_line(std::string_view(text)))
        if (!is_space(c)) code += c;
    return !code.empty() && all.find(code) ? code : "en";
}

int write_whole(const std::string &path, const std::string &text) {
    if (auto made = make_folders(std::string(folder_of(path))); !made) return fail_as(made.error().text);
    auto done = save(path, text);
    return done ? 0 : fail_as(done.error().text);
}
std::string env_text(const std::string &locale) { return "# The session language, set by entropy-language (Settings > Language).\nexport LANG=" + locale + "\n"; }

// locale -a writes en_US.utf8 for en_US.UTF-8.
std::string squashed(std::string_view s) {
    std::string out;
    for (char c : s)
        if (is_word(c) && c != '_') out += to_lower(c);
    return out;
}
bool generated(const std::string &locale) {
    const Answer all = capture({"locale", "-a"}, seconds(20), false);
    return std::ranges::any_of(lines(std::string_view(all.text)), [&](std::string_view line) { return squashed(line) == squashed(locale); });
}
// The one step that needs root. Its helper does it from a code of the registry alone.
int generate(const std::string &code, const std::string &locale) {
    if (generated(locale)) return 0;
    std::string generator = "/usr/bin/entropy-locale-generate";
    if (::access(generator.c_str(), X_OK)) generator = entropy_path() + "/bin/entropy-locale-generate";
    // A password may be asked: as long as somebody takes.
    const minutes time(30);
    if (::geteuid() == 0) return through({generator, code}, time);
    const Answer rules = capture({"sudo", "-n", "-l", "-l", generator, code}, seconds(20), false);
    if (rules.text.contains("!authenticate")) return through({"sudo", "-n", generator, code}, time);
    if (::isatty(0)) return through({"sudo", generator, code}, time);
    return through({"pkexec", generator, code}, time);
}

// Hyprland and the programs that services start take the new LANG, and the shell is started again to have it.
void apply(const std::string &locale) {
    if (environment("HYPRLAND_INSTANCE_SIGNATURE").empty()) return;
    auto told = ask({.words = {"hyprctl", "eval", "hl.env(\"LANG\", \"" + locale + "\", true)"}, .time = seconds(10)});
    if (!told || told->code) return;
    (void)ask({.words = {"entropy-restart-shell"}, .time = minutes(3)});
}

// A Chinese, Japanese or Korean language brings its input method, unless the user has one.
void seed_typing(const std::string &code) {
    const std::string_view method = code == "ja" ? "mozc" : code == "ko" ? "hangul" : code == "zh-CN" ? "pinyin" : code == "zh-TW" ? "chewing" : "";
    if (!method.empty()) through({"/usr/bin/python3", entropy_path() + "/default/input-methods/typing_setup.py", "seed-language", std::string(method)}, minutes(5));
}

int set_language(const std::string &code, const Json &all) {
    if (!all.find(code))
        return complain("Usage: entropy-language [<code>|list|locale [<code>]]\nUnknown language code: " + code + "\nRun 'entropy-language list' to see the available codes.");
    const std::string locale = field(all, code, "locale"), name = field(all, code, "name");
    if (!plain_locale(locale)) return fail_as("the registry names no usable locale for " + code);
    // The choice is kept once the locale exists: a cancelled password cannot leave the interface switched alone.
    if (int failed = generate(code, locale)) return failed;
    if (int failed = write_whole(language_file(), code + "\n")) return failed;
    seed_typing(code);
    if (int failed = write_whole(session_env(), env_text(locale))) return failed;
    apply(locale);
    return notify({"-g", "\xef\x86\xab", translated({"language.changed", name}), translated({"language.newApps"})});
}

// jq's @tsv.
std::string cell(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\\') out += "\\\\";
        else out += c;
    }
    return out;
}

}

int language(Words words) {
    const std::string command = words.empty() ? std::string() : words[0], second = words.size() > 1 ? words[1] : std::string();
    const Json all = registry();
    if (command.empty()) return say(now(all));
    if (command == "list") {
        if (all.keys.empty()) return fail_as("cannot read " + registry_path(), 2);
        struct Row { std::string key, name, code, english; };
        std::vector<Row> rows;
        for (const std::string &code : all.keys) {
            const std::string english = field(all, code, "englishName");
            rows.push_back({code == "en" ? "" : english, field(all, code, "name"), code, english});
        }
        std::ranges::stable_sort(rows, {}, &Row::key);
        std::string out;
        for (const Row &row : rows) out += cell(row.name) + "\t" + cell(row.code) + "\t" + cell(row.english) + "\n";
        return put(1, out) ? 0 : 1;
    }
    if (command == "seed") {
        // The end of an install: the locale is there and there is no session, so only files; a choice already made stays.
        if (!all.find(second)) return complain("Unknown language code: " + second);
        if (auto s = status(language_file()); s && s->st_size > 0) return 0;
        const std::string locale = field(all, second, "locale"), font = field(all, second, "font");
        if (!plain_locale(locale)) return fail_as("the registry names no usable locale for " + second);
        if (int failed = write_whole(session_env(), env_text(locale))) return failed;
        // A language with a font of its own starts on it, unless one was picked; before the language, so that a broken
        // install tries again.
        if (!font.empty() && !exists(home() + "/.config/fontconfig/fonts.conf") &&
            through({"entropy-font-set", font}, minutes(5), {"ENTROPY_FONT_HEADLESS=1"}))
            complain("Could not set " + font + ", the font for " + second);
        return write_whole(language_file(), second + "\n");
    }
    if (command == "locale") {
        const std::string code = second.empty() ? now(all) : second;
        if (!all.find(code)) return complain("Unknown language code: " + code);
        return say(field(all, code, "locale"));
    }
    return set_language(command, all);
}

}
