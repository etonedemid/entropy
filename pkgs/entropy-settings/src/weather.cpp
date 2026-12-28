// Author: etonedemid
// The weather: where for, how it is, and the sign for it. Without a place of the owner's it is for the city of the time zone, which nobody is asked for.
#include "common.hpp"
#include "weather.hpp"
#include <clocale>
#include <ctime>
#include <cwchar>
#include <cwctype>

namespace settings {
namespace {

std::string place_file() { return home() + "/.local/state/entropy/settings/weather.json"; }
// What curl got, or nothing: curl keeps the time.
std::optional<std::string> fetch(const std::string &address, int limit) {
    const Answer got = capture({"curl", "-fsS", "--max-time", std::to_string(limit), address}, seconds(limit + 2), false, 1U << 19U);
    return got.code ? std::nullopt : std::optional(got.text);
}
// The city of the computer's time zone.
std::optional<weather::City> zone_city() {
    std::string set = environment("ENTROPY_LOCALTIME");
    const std::string link = end_of(set.empty() ? "/etc/localtime" : set);
    constexpr std::string_view folder = "/zoneinfo/";
    const std::size_t at = link.find(folder);
    return at == std::string::npos ? std::nullopt : weather::city_of(std::string_view(link).substr(at + folder.size()), text_of("/usr/share/zoneinfo/zone.tab", 1U << 20U));
}
// The first letter as a capital, as ${place^} makes it in the session's locale.
std::string capital(std::string text) {
    std::setlocale(LC_CTYPE, "");
    std::mbstate_t state{};
    wchar_t letter = 0;
    const std::size_t taken = std::mbrtowc(&letter, text.data(), text.size(), &state);
    if (taken == 0 || taken > text.size()) return text;
    std::array<char, MB_LEN_MAX> bytes{};
    std::mbstate_t back{};
    const std::size_t written = std::wcrtomb(bytes.data(), static_cast<wchar_t>(std::towupper(static_cast<std::wint_t>(letter))), &back);
    if (written > bytes.size()) return text;
    return text.replace(0, taken, bytes.data(), written);
}

constexpr std::string_view usage = "Usage: entropy-weather-location [--set <name> [lat,lon] [--country <code>]|--clear]";

int store(Words words) {
    if (words.empty() || words[0].empty() || words[0].starts_with("--")) return complain(usage);
    const std::string name = words[0];
    std::string coords, country;
    for (words = words.subspan(1); !words.empty();) {
        if (words[0] == "--country") {
            if (words.size() < 2 || words[1].empty()) return complain(usage);
            country.clear();
            for (char c : words[1]) country += to_upper(c);
            if (country.size() != 2 || !is_upper(country[0]) || !is_upper(country[1])) return complain("Invalid country: " + words[1] + " (expected a two-letter ISO 3166-1 code)");
            words = words.subspan(2);
        } else if (words[0].starts_with("--") || !coords.empty()) {
            return complain(usage);
        } else {
            coords = words[0];
            words = words.subspan(1);
        }
    }
    Json place = Json::object();
    place.set("name", name);
    if (!coords.empty()) {
        const std::size_t comma = coords.find(',');
        const std::string_view lat = std::string_view(coords).substr(0, comma), lon = comma == std::string::npos ? std::string_view() : std::string_view(coords).substr(comma + 1);
        const auto shaped_lat = weather::degrees(lat, 1e300), shaped_lon = weather::degrees(lon, 1e300);
        if (!shaped_lat || !shaped_lon) return complain("Invalid coordinates: " + coords + " (expected lat,lon)");
        if (!weather::degrees(lat, 90) || !weather::degrees(lon, 180)) return complain("Invalid coordinates: " + coords + " (latitude -90 to 90, longitude -180 to 180)");
        Json number(0);
        number.text = *shaped_lat;
        place.set("latitude", number);
        number.text = *shaped_lon;
        place.set("longitude", number);
    }
    if (!country.empty()) place.set("country", country);
    std::string out = "{\n";
    for (std::size_t i = 0; i < place.keys.size(); ++i) out += std::string(i ? ",\n" : "") + "  " + Json(place.keys[i]).dump(false, true) + ": " + place.items[i].dump(false, true);
    out += "\n}\n";
    const std::string file = place_file();
    if (auto made = make_folders(std::string(folder_of(file))); !made) return fail_as(made.error().text);
    auto done = save(file, out);
    return done ? 0 : fail_as(done.error().text);
}

}

std::string location() {
    std::string name;
    if (is_file(place_file())) name = weather::name_of(text_of(place_file(), 1U << 16U), true);
    if (name.empty())
        if (auto city = zone_city()) name = city->name;
    // Anybody may have written the file, and it goes into a notice: one line of it, of a sensible length.
    std::erase_if(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; });
    if (name.size() > 200) name.clear();
    return name;
}

int weather_location(Words words) {
    const std::string command = words.empty() ? std::string() : words[0];
    if (command.empty()) {
        const std::string name = location();
        return name.empty() ? 1 : say(name);
    }
    if (command == "--set") return store(words.subspan(1));
    if (command == "--detected") {      // for the panel, in the shape of the file
        const auto city = zone_city();
        return city ? say("{\"name\":" + Json(city->name).dump(false, true) + ",\"latitude\":" + city->latitude + ",\"longitude\":" + city->longitude + ",\"country\":" + Json(city->country).dump(false, true) + "}") : 1;
    }
    if (command == "--clear") {
        if (::unlink(place_file().c_str()) && errno != ENOENT) return fail_as("cannot delete " + place_file());
        return 0;
    }
    return complain(usage);
}

int weather_status(Words) {
    const std::string place = location();
    std::optional<std::string> got;
    // The city of the time zone by its coordinates: names stand for more than one place.
    const auto city = zone_city();
    const std::string address = city && city->name == place ? city->latitude + "," + city->longitude : weather::url_word(place);
    if (!place.empty()) got = fetch("https://wttr.in/" + address + "?format=%t|%w", 4);
    if (got) std::erase(*got, '\n');
    if (!got || got->empty() || got->size() > 200) {
        through({"entropy-i18n", "weather.unavailable"}, seconds(10));
        return 1;
    }
    const std::size_t bar = got->find('|');
    std::string temperature = got->substr(0, bar), wind = bar == std::string::npos ? std::string() : got->substr(bar + 1);
    if (wind.ends_with('|') && wind.find('|') == wind.size() - 1) wind.pop_back();
    if (temperature.starts_with('+')) temperature.erase(0, 1);
    return through({"entropy-i18n", "weather.status", capital(place), temperature, wind}, seconds(10));
}

int weather_icon(Words) {
    // The location only when one is stored: without one the forecast finds the place by itself.
    std::string query;
    if (auto s = status(place_file()); s && s->st_size > 0)
        if (const std::string name = location(); !name.empty()) query = weather::url_word(name);
    auto got = fetch("https://wttr.in/" + query + "?format=j1", 3);
    const auto current = got ? weather::now(*got) : std::nullopt;
    if (!current) return 1;
    const std::time_t at = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&at, &local);
    const int minute = local.tm_hour * 60 + local.tm_min;
    const bool night = current->sunrise >= 0 && current->sunset >= 0 && (minute < current->sunrise || minute >= current->sunset);
    return say(weather::icon(current->code, night));
}

}
