// Author: etonedemid
// entropy-i18n
#include "words.hpp"
#include "keys.hpp"
#include "pass.hpp"
#include <limits>

using namespace entropy;

namespace keys {

std::string_view plural(std::string_view language, std::int64_t count) {
    using Few = std::initializer_list<std::string_view>;
    auto is = [&](Few these) { return std::ranges::find(these, language) != these.end(); };
    // No count has a smallest number that cannot be turned around: what is that far off comes from no script.
    const std::int64_t n = count < 0 ? -std::max(count, -std::numeric_limits<std::int64_t>::max()) : count, n10 = n % 10, n100 = n % 100;
    const bool millions = n != 0 && n % 1000000 == 0, some = n10 >= 2 && n10 <= 4 && (n100 < 12 || n100 > 14), one = n10 == 1 && n100 != 11;
    if (is({"ja", "ko", "zh-CN", "zh-TW", "th", "vi", "id", "ms"})) return "other";
    if (is({"hi", "bn", "fa", "si"})) return n <= 1 ? "one" : "other";
    if (is({"fr", "pt-BR"})) return n <= 1 ? "one" : millions ? "many" : "other";
    if (is({"ca", "es-MX", "it", "pt"})) return n == 1 ? "one" : millions ? "many" : "other";
    if (is({"fil"})) return n10 == 4 || n10 == 6 || n10 == 9 ? "other" : "one";
    if (is({"is"})) return one ? "one" : "other";
    if (is({"cs", "sk"})) return n == 1 ? "one" : n >= 2 && n <= 4 ? "few" : "other";
    if (is({"pl"})) return n == 1 ? "one" : some ? "few" : "many";
    if (is({"ru", "uk"})) return one ? "one" : some ? "few" : "many";
    if (is({"hr", "sr"})) return one ? "one" : some ? "few" : "other";
    if (is({"sl"})) return n100 == 1 ? "one" : n100 == 2 ? "two" : n100 >= 3 && n100 <= 4 ? "few" : "other";
    if (is({"lt"})) return n100 >= 11 && n100 <= 19 ? "other" : n10 == 1 ? "one" : n10 >= 2 ? "few" : "other";
    if (is({"lv"})) return n10 == 0 || (n100 >= 11 && n100 <= 19) ? "zero" : n10 == 1 ? "one" : "other";
    if (is({"ro"})) return n == 1 ? "one" : n == 0 || (n100 >= 1 && n100 <= 19) ? "few" : "other";
    if (is({"ar"})) return n == 0 ? "zero" : n == 1 ? "one" : n == 2 ? "two" : n100 >= 3 && n100 <= 10 ? "few" : n100 >= 11 ? "many" : "other";
    if (is({"he"})) return n == 1 ? "one" : n == 2 ? "two" : "other";
    if (is({"ga"})) return n == 1 ? "one" : n == 2 ? "two" : n >= 3 && n <= 6 ? "few" : n >= 7 && n <= 10 ? "many" : "other";
    return n == 1 ? "one" : "other";
}

std::string filled(std::string text, std::span<const std::string> arguments) {
    // By way of marks that no text has, one number after the other: "%10" is the first argument and a 0.
    auto mark = [](std::size_t i) { return "\x01" + std::to_string(i) + "\x02"; };
    for (std::size_t i = 1; i <= arguments.size(); ++i) replace_all(text, "%" + std::to_string(i), mark(i));
    for (std::size_t i = 1; i <= arguments.size(); ++i) replace_all(text, mark(i), arguments[i - 1]);
    return text;
}

bool is_plain_number(std::string_view text) {
    if (text.starts_with('-')) text.remove_prefix(1);
    std::size_t point = text.find('.');
    return all_digits(text.substr(0, point)) && (point == std::string_view::npos || all_digits(text.substr(point + 1)));
}

std::string Digits::write(std::string_view number) const {
    // The ten digits of a script stand one after the other, from its zero on; in UTF-8 only the last byte of it goes up.
    std::string out;
    for (char c : number) {
        if (c == '.') out += point;
        else if (!is_digit(c) || zero.empty()) out += c;
        else {
            std::string digit = zero.substr(0, letter(zero).size);
            digit.back() = static_cast<char>(digit.back() + (c - '0'));
            out += digit;
        }
    }
    return out;
}

std::optional<std::string> entry(const Json &catalog, std::string_view language, std::string_view key, std::optional<std::int64_t> count) {
    const Json *found = &catalog[key];
    if (found->kind() == Json::Kind::object) {
        const Json &form = (*found)[count ? plural(language, *count) : "other"];
        found = form.kind() == Json::Kind::nothing ? &(*found)["other"] : &form;
        // An entry that is there without a word in it: the other language is not asked.
        return found->kind() == Json::Kind::text ? std::string(found->text()) : std::string(key);
    }
    if (found->text().empty()) return std::nullopt;
    return std::string(found->text());
}

namespace {

std::string catalogs() { return desktop_folder() + "/default/i18n/"; }

std::string language() {
    std::string file = environment("ENTROPY_LANGUAGE_FILE");
    if (file.empty()) file = or_else("XDG_CONFIG_HOME", in_home(".config")) + "/entropy/language";
    const std::string text = text_of(file, text_limit);
    std::string name(first_line(text));
    std::erase_if(name, is_space);
    std::size_t dash = std::min(name.find('-'), name.size());
    auto letters = [](std::string_view part, auto kind) { return std::ranges::all_of(part, kind); };
    std::string_view all = name;
    bool good = dash >= 2 && dash <= 3 && letters(all.substr(0, dash), is_lower)
        && (dash == name.size() || (name.size() == dash + 3 && letters(all.substr(dash + 1), [](char c) { return is_lower(c) || is_upper(c); })));
    return good && is_file(catalogs() + name + "/cli.json") ? name : "en";
}
Json read_json(const std::string &path) {
    const std::string text = text_of(path, text_limit);
    return Json::read(text).value_or(Json());
}
Digits digits(const std::string &language) {
    if (language == "en") return {};
    const Json all = read_json(catalogs() + "locales.json");
    const Json &mine = all[language];
    Digits out;
    if (!mine["decimal"].text().empty()) out.point = mine["decimal"].text();
    if (!mine["zeroDigit"].text().empty()) out.zero = mine["zeroDigit"].text();
    return out;
}
std::string phrase_of(const std::string &key, std::vector<std::string> arguments, std::optional<std::int64_t> count) {
    const std::string mine = language();
    auto text = entry(read_json(catalogs() + mine + "/cli.json"), mine, key, count);
    if (!text && mine != "en") text = entry(read_json(catalogs() + "en/cli.json"), "en", key, count);
    if (std::ranges::any_of(arguments, is_plain_number)) {
        const Digits write = digits(mine);
        for (auto &argument : arguments)
            if (is_plain_number(argument)) argument = write.write(argument);
    }
    return filled(text.value_or(key), arguments);
}

}

std::string local_number(const std::string &value) { return is_plain_number(value) && !desktop_folder().empty() ? digits(language()).write(value) : value; }
std::string phrase(const std::string &key, const std::vector<std::string> &arguments) { return desktop_folder().empty() ? std::string() : phrase_of(key, arguments, std::nullopt); }

int translate(Words words) {
    if (!words.empty() && words.front() == "--number") {
        if (words.size() < 2 || !is_plain_number(words[1])) { note("Usage: entropy-i18n --number <value>"); return 1; }
        if (desktop_folder().empty()) { note("entropy-i18n: ENTROPY_PATH is not set"); return 1; }
        print(local_number(words[1]));
        return 0;
    }
    constexpr std::string_view usage = "Usage: entropy-i18n [--count <n>] <key> [args...]";
    std::optional<std::int64_t> count;
    const Words all = words;
    if (!words.empty() && words.front() == "--count") {
        std::string_view n = words.size() < 2 ? std::string_view() : std::string_view(words[1]);
        if (!is_plain_number(n) || n.contains('.')) { note(usage); return 1; }
        count = number<std::int64_t>(n);
        if (!count) return become_script("i18n", all);     // more than fits: jq counts on
        words = words.subspan(2);
    }
    if (words.empty() || words.front().empty()) { note(usage); return 1; }
    if (desktop_folder().empty()) { note("entropy-i18n: ENTROPY_PATH is not set"); return 1; }
    auto arguments = words.subspan(1);
    print(phrase_of(words.front(), {arguments.begin(), arguments.end()}, count));
    return 0;
}

}
