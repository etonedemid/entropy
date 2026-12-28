// Author: etonedemid
#include "python.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <entropy/files.hpp>
#include <entropy/text.hpp>
#include <limits>

using namespace entropy;

namespace usage {
namespace {

bool wide_space(long p) {
    return (p >= 0x09 && p <= 0x0d) || (p >= 0x1c && p <= 0x20) || p == 0x85 || p == 0xa0 || p == 0x1680 || (p >= 0x2000 && p <= 0x200a) || p == 0x2028 || p == 0x2029
        || p == 0x202f || p == 0x205f || p == 0x3000;
}

// How many bytes at I belong together, and whether they are a character: a bad sequence is replaced as far as it began well.
std::pair<std::size_t, bool> sequence(std::string_view s, std::size_t i) {
    const auto byte = [&](std::size_t at) { return at < s.size() ? static_cast<unsigned char>(s[at]) : 0U; };
    const unsigned first = byte(i);
    if (first < 0x80) return {1, true};
    std::size_t need = 0;
    unsigned low = 0x80, high = 0xbf;
    if (first >= 0xc2 && first < 0xe0) need = 1;
    else if (first >= 0xe0 && first < 0xf0) need = 2, low = first == 0xe0 ? 0xa0 : 0x80, high = first == 0xed ? 0x9f : 0xbf;
    else if (first >= 0xf0 && first < 0xf5) need = 3, low = first == 0xf0 ? 0x90 : 0x80, high = first == 0xf4 ? 0x8f : 0xbf;
    else return {1, false};
    for (std::size_t k = 1; k <= need; ++k, low = 0x80, high = 0xbf)
        if (byte(i + k) < low || byte(i + k) > high) return {k, false};
    return {need + 1, true};
}

}

std::string clean(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size();) {
        const auto [size, good] = sequence(s, i);
        if (good) out += s.substr(i, size);
        else out += "\xef\xbf\xbd";
        i += size;
    }
    return out;
}

std::string_view strip_left(std::string_view s) {
    while (!s.empty()) {
        std::size_t i = 0;
        if (!wide_space(utf8_next(s, i))) break;
        s.remove_prefix(i);
    }
    return s;
}
std::string_view strip(std::string_view s) {
    s = strip_left(s);
    while (!s.empty()) {
        std::size_t at = s.size() - 1;
        while (at > 0 && s.size() - at < 4 && (static_cast<unsigned char>(s[at]) & 0xc0U) == 0x80U) --at;
        std::size_t i = at;
        if (!wide_space(utf8_next(s, i)) || i != s.size()) break;
        s.remove_suffix(s.size() - at);
    }
    return s;
}

std::string float_text(double v) {
    if (std::isnan(v)) return "NaN";
    if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";
    std::array<char, 40> room{};
    const std::span<char> all(room);
    const auto got = std::to_chars(all.data(), std::to_address(all.end()), v, std::chars_format::scientific);
    const std::string_view text(room.data(), static_cast<std::size_t>(std::distance(all.data(), got.ptr)));
    const std::size_t e = text.find('e');
    std::string digits;
    for (char c : text.substr(0, e)) if (is_digit(c)) digits += c;
    const std::string sign = v < 0 || std::signbit(v) ? "-" : "";
    std::string_view power = text.substr(e + 1);
    const bool small = power.starts_with('-');
    if (power.starts_with('-') || power.starts_with('+')) power.remove_prefix(1);
    const int exponent = entropy::number<int>(power).value_or(0) * (small ? -1 : 1);
    if (exponent < -4 || exponent >= 16) {
        std::string out = sign + digits.substr(0, 1);
        if (digits.size() > 1) (out += '.') += digits.substr(1);
        const std::string size = std::to_string(std::abs(exponent));
        return out + (small ? "e-" : "e+") + (size.size() < 2 ? "0" : "") + size;
    }
    if (exponent < 0) return sign + "0." + std::string(static_cast<std::size_t>(-exponent - 1), '0') + digits;
    const auto whole = static_cast<std::size_t>(exponent) + 1;
    if (digits.size() <= whole) return sign + digits + std::string(whole - digits.size(), '0') + ".0";
    return sign + digits.substr(0, whole) + "." + digits.substr(whole);
}

namespace {
std::string repr(const Json &value) {
    if (value.type != Json::String) return str(value);
    // Only ever a name nobody sees: what a dict or list was that stands where a text belongs.
    const char quote = value.text.contains('\'') && !value.text.contains('"') ? '"' : '\'';
    std::string out(1, quote);
    for (char c : value.text) {
        if (c == quote || c == '\\') out += '\\';
        if (c == '\n') out += "\\n";
        else out += c;
    }
    return out += quote;
}
}

std::string str(const Json &value) {
    switch (value.type) {
    case Json::Null: return "None";
    case Json::Bool: return value.flag ? "True" : "False";
    case Json::Number:
        if (!value.is_int()) {
            const double v = value.num();
            return std::isnan(v) ? "nan" : std::isinf(v) ? (v < 0 ? "-inf" : "inf") : float_text(v);
        }
        return value.text == "-0" ? "0" : value.text;
    case Json::String: return value.text;
    default: break;
    }
    std::string out(1, value.type == Json::Array ? '[' : '{');
    for (std::size_t i = 0; i < value.items.size(); ++i) {
        if (i) out += ", ";
        if (value.type == Json::Object) out += repr(Json(value.keys[i])) + ": ";
        out += repr(value.items[i]);
    }
    return out += value.type == Json::Array ? ']' : '}';
}

std::string slashes(std::string_view path) {
    // Two slashes in front stay, three do not.
    std::string root = !path.starts_with('/') ? "" : path.starts_with("//") && !path.starts_with("///") ? "//" : "/", out;
    for (std::string_view rest = path; !rest.empty();) {
        const std::string_view part = rest.substr(0, rest.find('/'));
        rest.remove_prefix(std::min(rest.size(), part.size() + 1));
        if (part.empty() || part == ".") continue;
        if (!out.empty()) out += '/';
        out += part;
    }
    out = root + out;
    return out.empty() ? "." : out;
}

std::string expanded(std::string_view path) {
    if (!path.starts_with('~')) return std::string(path);
    if (path != "~" && !path.starts_with("~/")) return std::string(path);       // ~somebody: not ours to look up
    std::string home = environment("HOME");
    while (home.ends_with('/')) home.pop_back();
    home += path.substr(1);
    return home.empty() ? "/" : home;
}

std::string with_variables(std::string_view path) {
    std::string out;
    for (std::size_t i = 0; i < path.size();) {
        if (path[i] != '$') { out += path[i++]; continue; }
        std::size_t end = i + 1;
        std::string name;
        if (end < path.size() && path[end] == '{') {
            const std::size_t close = path.find('}', end);
            if (close != std::string_view::npos) name = path.substr(end + 1, close - end - 1), end = close + 1;
        } else {
            while (end < path.size() && is_word(path[end])) ++end;
            name = path.substr(i + 1, end - i - 1);
        }
        const char *value = name.empty() || name.contains('\0') ? nullptr : std::getenv(name.c_str());
        if (value) out += value;
        else out += path.substr(i, std::max<std::size_t>(end - i, 1));
        i = std::max(end, i + 1);
    }
    return out;
}

std::string resolved(const std::string &path) {
    std::error_code error;
    auto whole = std::filesystem::absolute(path, error);
    if (error) return slashes(path);
    auto real = std::filesystem::weakly_canonical(whole, error);
    std::string out = error ? whole.lexically_normal().string() : real.string();
    while (out.size() > 1 && out.ends_with('/')) out.pop_back();
    return out;
}

std::string last_part(std::string_view model) {
    while (model.ends_with('/')) model.remove_suffix(1);
    return std::string(base_name(model));
}

bool space_free_digits(std::string_view text, std::size_t most) {
    return !text.empty() && text.size() <= most && std::ranges::all_of(text, is_digit);
}

std::optional<double> float_of(std::string_view text) {
    text = strip(text);
    std::string plain;
    bool dot = false, power = false;
    std::string_view rest = text;
    if (rest.starts_with('-') || rest.starts_with('+')) {
        if (rest.front() == '-') plain = "-";
        rest.remove_prefix(1);
    }
    const std::string word = lower(rest);
    if (word == "inf" || word == "infinity") return plain.empty() ? std::numeric_limits<double>::infinity() : -std::numeric_limits<double>::infinity();
    if (word == "nan") return std::numeric_limits<double>::quiet_NaN();
    for (std::size_t i = 0; i < rest.size(); ++i) {
        const char c = rest[i];
        const bool after = i > 0 && is_digit(rest[i - 1]), before = i + 1 < rest.size() && is_digit(rest[i + 1]);
        if (is_digit(c)) plain += c;
        else if (c == '_') { if (!after || !before) return std::nullopt; }
        else if (c == '.' && !dot && !power) { if (!after && !before) return std::nullopt; dot = true; plain += c; }
        else if ((c == 'e' || c == 'E') && !power && (after || (i > 1 && rest[i - 1] == '.' && is_digit(rest[i - 2])))) {
            power = true; plain += 'e';
            if (i + 1 < rest.size() && (rest[i + 1] == '-' || rest[i + 1] == '+')) plain += rest[++i];
            if (i + 1 >= rest.size() || !is_digit(rest[i + 1])) return std::nullopt;
        } else return std::nullopt;
    }
    if (!std::ranges::any_of(plain, is_digit)) return std::nullopt;
    return std::strtod(plain.c_str(), nullptr);
}

std::int64_t rounded(double v) { return !std::isfinite(v) || v < 0 || v >= 1e15 ? 0 : static_cast<std::int64_t>(std::nearbyint(v)); }
std::int64_t number(const Json &value) {
    if (value.type == Json::Number) return rounded(value.num());
    if (value.type == Json::String) return rounded(float_of(value.text).value_or(0));
    return 0;
}
std::int64_t token_count(const Json &value) { return value.type == Json::Number ? rounded(value.num()) : 0; }

Json real(double value) {
    Json out(0);
    out.text = float_text(value);
    return out;
}
Json normal(const Json &value) {
    Json out = value;
    if (value.type == Json::Number) {
        if (value.is_int()) { if (value.text == "-0") out.text = "0"; }
        else if (const double v = value.num(); std::isfinite(v)) out.text = float_text(v);
        else out.text = "0";
    }
    for (Json &item : out.items) item = normal(item);
    return out;
}

// ---- times ----------------------------------------------------------------------------------------------------------------------
namespace {

using std::chrono::sys_days;
std::int64_t civil(int year, int month, int day) {
    return sys_days(std::chrono::year(year) / std::chrono::month(static_cast<unsigned>(month)) / std::chrono::day(static_cast<unsigned>(day))).time_since_epoch().count();
}
int month_days(int year, int month) {
    if (month < 1 || month > 12) return 0;
    return static_cast<int>(static_cast<unsigned>((std::chrono::year(year) / std::chrono::month(static_cast<unsigned>(month)) / std::chrono::last).day()));
}
Day packed(std::int64_t days) {
    const std::chrono::year_month_day d{sys_days(std::chrono::days(days))};
    return static_cast<int>(d.year()) * 10000 + static_cast<int>(static_cast<unsigned>(d.month())) * 100 + static_cast<int>(static_cast<unsigned>(d.day()));
}

std::optional<int> digits(std::string_view s, std::size_t at, std::size_t n) {
    if (at > s.size() || s.size() - at < n || !space_free_digits(s.substr(at, n), 6)) return std::nullopt;
    return entropy::number<int>(s.substr(at, n));
}

struct Clock {
    int hour = 0, minute = 0, second = 0, micro = 0;
    bool more = false;                                      // a character behind it, which only a zone may follow
};
std::optional<Clock> clock_of(std::string_view s) {
    std::array<int, 3> part{};
    std::size_t at = 0;
    bool colon = false, fraction = false;
    for (std::size_t n = 0; n < 3 && !fraction; ++n) {
        const auto value = digits(s, at, 2);
        if (!value) return std::nullopt;
        part.at(n) = *value;
        at += 2;
        if (at == s.size()) return Clock{part[0], part[1], part[2], 0};
        const char c = s[at++];
        if (n == 0) colon = c == ':';
        fraction = c == '.' || c == ',';
        if (fraction && (n < 2 || at == s.size())) return std::nullopt;
        if (fraction) continue;
        if (at == s.size()) return Clock{part[0], part[1], part[2], 0, true};
        if (!colon) --at;
        else if (c != ':' || n == 2) return std::nullopt;
    }
    Clock out{part[0], part[1], part[2], 0};
    const std::string_view rest = s.substr(at);
    if (!std::ranges::all_of(rest, is_digit)) return std::nullopt;
    for (std::size_t i = 0; i < 6; ++i) out.micro = out.micro * 10 + (i < rest.size() ? rest[i] - '0' : 0);
    return out;
}

std::size_t separator(std::string_view s) {
    if (s.size() == 7) return 7;
    const auto digit = [&](std::size_t i) { return i < s.size() && is_digit(s[i]); };
    if (s[4] == '-') {
        if (s[5] != 'W') return 10;
        if (s.size() > 8 && s[8] == '-') {
            if (s.size() == 9) return std::string_view::npos;
            return digit(10) ? 8 : 10;
        }
        return 8;
    }
    if (s[4] != 'W') return 8;
    std::size_t i = 7;
    while (digit(i)) ++i;
    return i < 9 ? i : i % 2 == 0 ? 7 : 8;
}

struct Date { int year = 0, month = 0, day = 0; };
std::optional<Date> date_of(std::string_view s) {
    if (s.size() != 7 && s.size() != 8 && s.size() != 10) return std::nullopt;
    const auto year = digits(s, 0, 4);
    if (!year) return std::nullopt;
    const bool dash = s[4] == '-';
    std::size_t at = dash ? 5 : 4;
    if (at < s.size() && s[at] == 'W') {
        const auto week = digits(s, at + 1, 2);
        if (!week) return std::nullopt;
        at += 3;
        int day = 1;
        if (s.size() > at) {
            if ((s[at] == '-') != dash) return std::nullopt;
            if (dash) ++at;
            const auto given = digits(s, at, 1);
            if (!given || s.size() != at + 1) return std::nullopt;
            day = *given;
        }
        if (*year < 1 || *week < 1 || *week > 53 || day < 1 || day > 7) return std::nullopt;
        // The week with the fourth of January is the first.
        const std::int64_t fourth = civil(*year, 1, 4), monday = fourth - (fourth + 3) % 7 - ((fourth + 3) % 7 < 0 ? 7 : 0);
        if (*week == 53) {
            const std::int64_t next = civil(*year + 1, 1, 4), then = next - (next + 3) % 7 - ((next + 3) % 7 < 0 ? 7 : 0);
            if (monday + 52 * 7 >= then) return std::nullopt;
        }
        const Day found = packed(monday + (*week - 1) * 7 + day - 1);
        return Date{found / 10000, found / 100 % 100, found % 100};
    }
    const auto month = digits(s, at, 2);
    if (!month) return std::nullopt;
    at += 2;
    if ((at < s.size() && s[at] == '-') != dash) return std::nullopt;
    if (dash) ++at;
    const auto day = digits(s, at, 2);
    if (!day || s.size() != at + 2) return std::nullopt;
    return Date{*year, *month, *day};
}

std::string two(int n) { return (n < 10 ? "0" : "") + std::to_string(n); }
std::string padded(int n, std::size_t size) {
    std::string out = std::to_string(n);
    return out.size() < size ? std::string(size - out.size(), '0') + out : out;
}

// The offset of local time at SECONDS, and the wall clock as if it were UTC.
std::int64_t wall(std::int64_t seconds) {
    const std::time_t at = seconds;
    std::tm local{};
    if (!::localtime_r(&at, &local)) return seconds;
    return seconds + local.tm_gmtoff;
}

}

std::optional<Time> from_iso(std::string_view text) {
    if (text.size() < 7 || std::ranges::any_of(text.substr(0, 10), [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) return std::nullopt;
    std::size_t cut = separator(text);
    if (cut == std::string_view::npos) return std::nullopt;
    auto date = date_of(text.substr(0, cut));
    if (!date) return std::nullopt;
    // One character stands between the two, whatever it is.
    std::size_t behind = cut;
    if (behind < text.size()) (void)utf8_next(text, behind);
    if (cut < text.size() && behind >= text.size()) return std::nullopt;
    const std::string_view rest = text.substr(std::min(behind, text.size()));
    Time out;
    bool next_day = false;
    if (!rest.empty()) {
        if (rest.size() < 2 || std::ranges::any_of(rest, [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) return std::nullopt;
        std::size_t mark = rest.find('-');
        if (mark == std::string_view::npos) mark = rest.find('+');
        if (mark == std::string_view::npos) mark = rest.find('Z');
        const auto clock = clock_of(rest.substr(0, mark));
        if (!clock || (clock->more && mark == std::string_view::npos)) return std::nullopt;
        out.hour = clock->hour, out.minute = clock->minute, out.second = clock->second, out.micro = clock->micro;
        if (out.hour == 24) {
            if (out.minute || out.second || out.micro) return std::nullopt;
            out.hour = 0;
            next_day = true;
        }
        if (mark != std::string_view::npos) {
            out.zoned = true;
            const std::string_view zone = rest.substr(mark + 1);
            if (rest[mark] != 'Z' || !zone.empty()) {
                if (zone.size() < 2 || zone.size() == 3 || rest[mark] == 'Z') return std::nullopt;
                const auto off = clock_of(zone);
                if (!off || off->more) return std::nullopt;
                const std::int64_t micros = ((off->hour * 60LL + off->minute) * 60 + off->second) * 1'000'000 + off->micro;
                if (micros >= 86'400'000'000) return std::nullopt;
                const int sign = rest[mark] == '-' ? -1 : 1;
                out.offset = static_cast<int>(micros / 1'000'000) * sign;
                out.offset_micro = off->micro * sign;
            }
        }
    }
    if (next_day && date->day >= 1 && date->day <= month_days(date->year, date->month)) {
        const Day then = packed(civil(date->year, date->month, date->day) + 1);
        date = Date{then / 10000, then / 100 % 100, then % 100};
    }
    if (date->year < 1 || date->year > 9999 || date->day < 1 || date->day > month_days(date->year, date->month) || out.hour > 23 || out.minute > 59 || out.second > 59) return std::nullopt;
    out.year = date->year, out.month = date->month, out.day = date->day;
    return out;
}

std::string iso(const Time &t) {
    std::string out = padded(t.year, 4) + "-" + two(t.month) + "-" + two(t.day) + "T" + two(t.hour) + ":" + two(t.minute) + ":" + two(t.second);
    if (t.micro) out += "." + padded(t.micro, 6);
    if (!t.zoned) return out;
    const int off = std::abs(t.offset), micro = std::abs(t.offset_micro);
    out += (t.offset < 0 || t.offset_micro < 0 ? "-" : "+") + two(off / 3600) + ":" + two(off / 60 % 60);
    if (off % 60 || micro) out += ":" + two(off % 60);
    if (micro) out += "." + padded(micro, 6);
    return out;
}

std::int64_t seconds_of(const Time &t) {
    const std::int64_t plain = civil(t.year, t.month, t.day) * 86400 + t.hour * 3600 + t.minute * 60 + t.second;
    if (t.zoned) return plain - t.offset - (t.offset_micro > t.micro ? 1 : 0);
    // The first of two moments when a clock is set back, as datetime.timestamp() with fold=0.
    const std::int64_t first = wall(plain) - plain, one = plain - first, there = wall(one);
    std::int64_t second = first;
    if (there == plain) {
        const std::int64_t before = one - 86400;
        second = wall(before) - before;
        if (first == second) return one;
    } else second = there - one;
    const std::int64_t two_ = plain - second;
    if (wall(two_) == plain) return two_;
    if (there == plain) return one;
    return std::max(one, two_);
}

std::optional<std::string> iso_utc(double seconds) {
    if (!std::isfinite(seconds)) return std::nullopt;
    const double whole = std::floor(seconds);
    auto micro = static_cast<std::int64_t>(std::nearbyint((seconds - whole) * 1e6));
    if (whole < -62135596800.0 || whole > 253402300799.0) return std::nullopt;
    auto at = static_cast<std::int64_t>(whole);
    if (micro >= 1'000'000) micro -= 1'000'000, ++at;
    const std::int64_t days = (at >= 0 ? at : at - 86399) / 86400, rest = at - days * 86400;
    const Day day = packed(days);
    return iso({day / 10000, day / 100 % 100, day % 100, static_cast<int>(rest / 3600), static_cast<int>(rest / 60 % 60), static_cast<int>(rest % 60), static_cast<int>(micro), true, 0, 0});
}

std::string iso_now(std::int64_t later) {
    const auto now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const std::int64_t at = now / 1'000'000 + later, days = at / 86400, rest = at % 86400;
    if (later > 200'000'000'000) return {};
    const Day day = packed(days);
    return iso({day / 10000, day / 100 % 100, day % 100, static_cast<int>(rest / 3600), static_cast<int>(rest / 60 % 60), static_cast<int>(rest % 60), static_cast<int>(now % 1'000'000), true, 0, 0});
}

std::int64_t now_ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

Day day_at(std::int64_t seconds) {
    if (seconds < 900'000'000 || seconds > 4'200'000'000) return no_day;
    const std::time_t at = seconds;
    std::tm local{};
    if (!::localtime_r(&at, &local)) return no_day;
    const int year = local.tm_year + 1900;
    return year < 2000 || year > 2100 ? no_day : year * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
}
Day today() { return day_at(now_ms() / 1000); }
Day days_before(Day day, int days) { return packed(civil(day / 10000, day / 100 % 100, day % 100) - days); }
std::string date(Day day) { return padded(day / 10000, 4) + "-" + two(day / 100 % 100) + "-" + two(day % 100); }

namespace {
// Seconds of a number that may be milliseconds. As the scripts: the floor first, then the thousandth.
std::optional<double> counted_seconds(const Json &value) {
    double v = 0;
    if (value.type == Json::Number) v = value.num();
    else if (value.type == Json::String && space_free_digits(strip(value.text), 20)) v = std::strtod(std::string(strip(value.text)).c_str(), nullptr);
    else return std::nullopt;
    return v;
}
}

Day local_day(const Json *value) {
    if (!value || value->type == Json::Null) return on_scan;
    if (const auto v = counted_seconds(*value)) {
        if (rounded(*v) <= 0) return no_day;
        double seconds = std::floor(*v);
        if (seconds > 1e10) seconds /= 1000;
        return day_at(static_cast<std::int64_t>(std::floor(seconds)));
    }
    if (value->type != Json::String) return no_day;
    std::string text(strip(value->text));
    replace_all(text, "Z", "+00:00");
    const auto time = from_iso(text);
    if (!time) return no_day;
    if (time->zoned) return day_at(seconds_of(*time));
    return time->year < 2000 || time->year > 2100 ? no_day : time->year * 10000 + time->month * 100 + time->day;
}

std::int64_t moment(const Json *value) {
    if (!value || value->type == Json::Null || value->type == Json::Bool) return no_moment;
    if (const auto v = counted_seconds(*value)) {
        const std::int64_t seconds = rounded(*v);
        return seconds > 10'000'000'000 ? seconds * 1000 : seconds * 1'000'000;
    }
    if (value->type != Json::String) return no_moment;
    std::string text(strip(value->text));
    replace_all(text, "Z", "+00:00");
    const auto time = from_iso(text);
    return time ? seconds_of(*time) * 1'000'000 + (time->offset_micro > time->micro ? 1'000'000 : 0) + time->micro - time->offset_micro : no_moment;
}

// Made once, by the first Refresh, before there is a second thread: while one is in localtime_r, tzname is null for the others.
const std::string &zone() {
    static const std::string all = [] {
        ::tzset();
        const std::int64_t now = now_ms() / 1000;
        std::string out = environment("TZ") + "|" + link_text("/etc/localtime") + "|" + std::string(::tzname[0]) + "|" + std::string(::tzname[1]);
        for (int month = 0; month < 12; ++month) out += "|" + std::to_string(wall(now - month * 2'629'800) - (now - month * 2'629'800));
        return out;
    }();
    return all;
}

// ---- lines ----------------------------------------------------------------------------------------------------------------------
namespace {

class Picker {
    std::string_view s;
    std::size_t i = 0, kept = 0;
    int depth = 0;

    [[nodiscard]] bool at(char c) const { return i < s.size() && s[i] == c; }
    void space() { while (at(' ') || at('\t') || at('\n') || at('\r')) ++i; }
    bool take(char c) { space(); return at(c) ? (++i, true) : false; }
    bool word(std::string_view w) { return s.substr(i).starts_with(w) ? (i += w.size(), true) : false; }
    bool number_part() {
        const std::size_t start = i;
        while (i < s.size() && is_digit(s[i])) ++i;
        return i > start;
    }
    std::optional<long> hex4() {
        if (s.size() - i < 4) return std::nullopt;
        long p = 0;
        for (char c : s.substr(i, 4)) {
            const int digit = hex_digit(c);
            if (digit < 0) return std::nullopt;
            p = p << 4 | digit;
        }
        i += 4;
        return p;
    }
    // To the next byte that ends plain text. Blocks without one go by at once: most of a transcript is text nobody wants here.
    void plain() {
        const auto special = [](char c) { return static_cast<unsigned>(c == '"') | static_cast<unsigned>(c == '\\') | static_cast<unsigned>(static_cast<unsigned char>(c) < 0x20); };
        constexpr std::size_t block = 32;
        for (;;) {
            if (s.size() - i >= block) {
                unsigned any = 0;
                for (char c : s.substr(i, block)) any |= special(c);
                if (!any) { i += block; continue; }
            }
            while (i < s.size() && !special(s[i])) ++i;
            return;
        }
    }
    bool string(std::string *out, std::size_t most = std::string::npos) {
        if (!take('"')) return false;
        const auto room = [&] { return out && out->size() < most; };
        bool broken = false;
        for (;;) {
            const std::size_t from = i;
            plain();
            if (room()) {
                const std::string_view part = s.substr(from, std::min(i - from, most - out->size()));
                broken = broken || !json_read::valid_utf8(part);
                *out += part;
            }
            if (i >= s.size()) return false;
            const char c = s[i++];
            if (c == '"') break;
            if (c != '\\' || i >= s.size()) return false;
            const char e = s[i++];
            if (e != 'u') {
                constexpr std::string_view from_ = "\"\\/bfnrt", to = "\"\\/\b\f\n\r\t";
                const std::size_t found = from_.find(e);
                if (found == std::string_view::npos) return false;
                if (room()) *out += to[found];
                continue;
            }
            auto p = hex4();
            if (!p) return false;
            if (*p >= 0xd800 && *p < 0xdc00 && s.substr(i).starts_with("\\u")) {
                const std::size_t back = i;
                i += 2;
                const auto low = hex4();
                if (!low) return false;
                if (*low >= 0xdc00 && *low < 0xe000) *p = 0x10000 + ((*p - 0xd800) << 10) + (*low - 0xdc00);
                else i = back;
            }
            if (room()) utf8_put(*out, *p);
        }
        // An escape can stand for half a character, which is no bad byte. Only what was written badly is replaced.
        if (broken) {
            std::string better;
            for (std::size_t k = 0; k < out->size();) {
                std::size_t next = k;
                const long p = utf8_next(*out, next);
                if (p >= 0) { better += out->substr(k, next - k); k = next; continue; }
                better += "\xef\xbf\xbd";
                k += std::max<std::size_t>(1, sequence(*out, k).first);
            }
            *out = std::move(better);
        }
        return true;
    }
    static const Want *wanted(std::span<const Want> all, std::string_view key) {
        const auto found = std::ranges::find_if(all, [&](const Want &w) { return w.key == key || w.key == "*"; });
        return found == all.end() ? nullptr : std::to_address(found);
    }
public:
    explicit Picker(std::string_view text) : s(text) {}
    [[nodiscard]] bool done() { space(); return i == s.size(); }

    bool value(Json *v, std::span<const Want> only, std::size_t most = std::string::npos) {
        space();
        if (i >= s.size() || (v && ++kept > 500'000)) return false;
        const char c = s[i];
        if (c == '"') {
            if (v) v->type = Json::String;
            return string(v ? &v->text : nullptr, most);
        }
        if (c == '{' || c == '[') {
            if (++depth > 1000) return false;
            ++i;
            if (v) v->type = c == '{' ? Json::Object : Json::Array;
            const char close = c == '{' ? '}' : ']';
            if (!take(close)) {
                do {
                    std::string key;
                    const Want *want = nullptr;
                    if (c == '{') {
                        if (v) v->flag = true;
                        space();
                        if (!string(v ? &key : nullptr) || !take(':')) return false;
                        want = v && !only.empty() ? wanted(only, key) : nullptr;
                    }
                    if (!v || (c == '{' && !only.empty() && !want)) {
                        if (!value(nullptr, {})) return false;
                        continue;
                    }
                    Json item;
                    if (!value(&item, c == '[' ? only : want ? want->inside : std::span<const Want>(), want ? want->most : most)) return false;
                    if (v->keys.size() > 2000) return false;            // no record of ours has as many, and each is compared with all
                    if (c == '[') v->push(std::move(item));
                    else v->set(key, std::move(item));
                } while (take(','));
                if (!take(close)) return false;
            }
            --depth;
            return true;
        }
        const auto is = [&](Json what) { if (v) *v = std::move(what); return true; };
        if (word("true")) return is(true);
        if (word("false")) return is(false);
        if (word("null")) return true;
        const std::size_t start = i;
        if (!word("NaN") && !word("Infinity") && !word("-Infinity")) {
            word("-");
            if (!word("0") && !number_part()) return false;
            std::size_t mark = i;
            if (i - start > 4300) return false;             // Python takes no longer one
            if (word(".") && !number_part()) i = mark;
            mark = i;
            if (word("e") || word("E")) {
                word("+") || word("-");
                if (!number_part()) i = mark;
            }
        }
        if (v) v->type = Json::Number, v->text = s.substr(start, i - start);
        return true;
    }
};

}

std::optional<Json> pick(std::string_view text, std::span<const Want> wanted) {
    Picker picker(text);
    Json out;
    if (!picker.value(&out, wanted) || !picker.done()) return std::nullopt;
    return out;
}

bool given(const Json &value) { return value.type == Json::Object ? value.flag || !value.items.empty() : value.truthy(); }
const Json &either(const Json &a, const Json &b) { return given(a) ? a : b; }

std::string dump(const Json &value) { return value.dump(true, true); }
std::string sorted_dump(const Json &value) {
    struct Sorter {
        Json operator()(const Json &from) const {
            Json out = from;
            if (from.type == Json::Object) {
                std::vector<std::size_t> order(from.keys.size());
                std::iota(order.begin(), order.end(), std::size_t{0});
                std::ranges::sort(order, [&](std::size_t a, std::size_t b) { return from.keys[a] < from.keys[b]; });
                for (std::size_t i = 0; i < order.size(); ++i) out.keys[i] = from.keys[order[i]], out.items[i] = (*this)(from.items[order[i]]);
            } else for (Json &item : out.items) item = (*this)(item);
            return out;
        }
    };
    return dump(Sorter{}(value));
}

}
