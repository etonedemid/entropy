// Author: etonedemid
// What comes from the weather's address, what the time zone says about the place, and what is made of both.
#pragma once
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <algorithm>

namespace settings::weather {

// jq's @uri.
inline std::string url_word(std::string_view text) {
    constexpr std::string_view hex = "0123456789ABCDEF";
    std::string out;
    for (char c : text) {
        if (entropy::is_digit(c) || entropy::is_upper(c) || entropy::is_lower(c) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
        else out += {'%', hex[static_cast<unsigned char>(c) >> 4], hex[static_cast<unsigned char>(c) & 15]};
    }
    return out;
}
// The name in a stored location or in the answer about where we are.
inline std::string name_of(std::string_view text, bool only_text) {
    auto read = Json::parse(text);
    if (!read) return {};
    const Json &name = (*read)["name"];
    if (name.type == Json::Null || (name.type == Json::Bool && !name.flag) || (only_text && !name.is_string())) return {};
    return name.str();
}
// -?[0-9]+(\.[0-9]+)?, as jq writes it: no zeros before the first digit that counts.
inline std::optional<std::string> degrees(std::string_view text, double most) {
    std::string_view rest = text;
    const bool minus = rest.starts_with('-');
    if (minus) rest.remove_prefix(1);
    const std::size_t point = rest.find('.');
    auto digits = [](std::string_view s) { return !s.empty() && std::ranges::all_of(s, entropy::is_digit); };
    if (!digits(rest.substr(0, point)) || (point != std::string_view::npos && !digits(rest.substr(point + 1)))) return std::nullopt;
    const auto value = entropy::number<double>(rest);
    if (!value || *value > most) return std::nullopt;
    while (rest.size() > 1 && rest[0] == '0' && entropy::is_digit(rest[1])) rest.remove_prefix(1);
    return (minus ? "-" : "") + std::string(rest);
}
// The city that a time zone is named after.
struct City {
    std::string name, latitude, longitude, country;
};
// "+4230" or "-0583000": a sign, two or three digits of degrees, minutes and perhaps seconds. In degrees, without a point where none is needed.
inline std::string angle(std::string_view text) {
    if (text.size() < 5 || (text[0] != '+' && text[0] != '-')) return {};
    const std::string_view all = text.substr(1);
    const std::size_t whole = all.size() == 4 || all.size() == 6 ? 2 : 3;
    const auto deg = entropy::number<long>(all.substr(0, whole)), min = entropy::number<long>(all.substr(whole, 2)), sec = all.size() > whole + 2 ? entropy::number<long>(all.substr(whole + 2)) : std::optional(0L);
    if (all.size() > 7 || all.size() < 4 || !std::ranges::all_of(all, entropy::is_digit) || !deg || !min || !sec) return {};
    const long parts = ((*deg * 3600 + *min * 60 + *sec) * 1000 + 1800) / 3600;      // thousandths of a degree: a hundred meters
    std::string out = std::to_string(parts / 1000), rest = std::to_string(1000 + parts % 1000).substr(1);
    while (rest.ends_with('0')) rest.pop_back();
    return (text[0] == '-' && parts ? "-" : "") + out + (rest.empty() ? "" : "." + rest);
}
// ZONE's row in TABLE (zone.tab: country, coordinates, zone, each behind a tab).
inline std::optional<City> city_of(std::string_view zone, std::string_view table) {
    if (zone.empty()) return std::nullopt;
    for (std::string_view rest = table; !rest.empty();) {
        const std::size_t end = rest.find('\n');
        const std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
        const std::size_t one = line.find('\t'), two = one == std::string_view::npos ? one : line.find('\t', one + 1);
        if (line.starts_with('#') || two == std::string_view::npos || line.substr(two + 1, line.substr(two + 1).find('\t')) != zone) continue;
        const std::string_view where = line.substr(one + 1, two - one - 1);
        const std::size_t second = where.find_first_of("+-", 1);
        if (second == std::string_view::npos) return std::nullopt;
        City city{std::string(zone.substr(zone.rfind('/') + 1)), angle(where.substr(0, second)), angle(where.substr(second)), std::string(line.substr(0, 2))};
        std::ranges::replace(city.name, '_', ' ');
        return city.latitude.empty() || city.longitude.empty() ? std::nullopt : std::optional(city);
    }
    return std::nullopt;
}
// "06:12 AM" as minutes of the day.
inline std::optional<int> clock(std::string_view text) {
    const std::size_t colon = text.find(':');
    if (colon == std::string_view::npos || colon < 1 || colon > 2 || text.size() != colon + 6 || text[colon + 3] != ' ') return std::nullopt;
    const auto hour = entropy::number<unsigned>(text.substr(0, colon)), minute = entropy::number<unsigned>(text.substr(colon + 1, 2));
    const std::string_view half = text.substr(colon + 4);
    if (!hour || !minute || (half != "AM" && half != "PM")) return std::nullopt;
    if (*hour > 12 || *minute > 59) return -1;     // a time of the right shape that no day has
    return static_cast<int>(*hour % 12 * 60 + *minute + (half == "PM" ? 720 : 0));
}

struct Now {
    std::string code;
    int sunrise, sunset;     // minutes of the day, -1 unknown
};
inline std::optional<Now> now(std::string_view text) {
    auto read = Json::parse(text);
    if (!read) return std::nullopt;
    auto first = [](const Json &list) { return list.type == Json::Array && !list.items.empty() ? list.items.front() : Json(); };
    const Json current = first((*read)["current_condition"]), today = first((*read)["weather"]), sun = first(today["astronomy"]);
    const std::string code = current["weatherCode"].type == Json::Null ? "" : current["weatherCode"].str();
    const auto rise = clock(sun["sunrise"].text), set = clock(sun["sunset"].text);
    if (code.empty() || !std::ranges::all_of(code, entropy::is_digit) || !rise || !set) return std::nullopt;
    return Now{code, *rise, *set};
}

// The sign for a condition, by day and by night, in the Nerd Font's weather letters.
inline std::string_view icon(std::string_view code, bool night) {
    struct Sign { std::string_view codes, day, night; };
    static constexpr auto signs = std::to_array<Sign>({
        {" 113 ", "\ue30d", "\ue32b"},
        {" 116 ", "\ue302", "\ue32e"},
        {" 119 122 ", "\ue33d", "\ue33d"},
        {" 143 248 260 ", "\ue313", "\ue313"},
        {" 176 263 353 ", "\ue308", "\ue333"},
        {" 179 227 230 323 326 368 ", "\ue30a", "\ue327"},
        {" 182 185 281 284 311 314 317 320 350 362 365 374 377 ", "\ue3ad", "\ue3ad"},
        {" 200 386 389 392 395 ", "\ue31d", "\ue31d"},
        {" 266 293 296 299 302 305 308 356 359 ", "\ue318", "\ue318"},
        {" 329 332 335 338 371 ", "\ue31a", "\ue31a"},
    });
    const std::string word = " " + std::string(code) + " ";
    for (const Sign &sign : signs)
        if (sign.codes.find(word) != std::string_view::npos) return night ? sign.night : sign.day;
    return "\ue33d";
}

}
