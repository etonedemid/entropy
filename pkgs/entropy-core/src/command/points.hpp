// Author: etonedemid
// Checkpoints as snapper's own files describe them (entropy/points.py). Only looking. Going back is in src/reverse.
#pragma once
#include "asked.hpp"
#include <functional>

namespace command {

struct Point {
    std::string id, scope, kind, reason;
    std::optional<std::string> path;
    long time = 0;
    unsigned long number = 0;
    bool pinned = false, foreign = false;       // foreign: something else made it, and it is never pruned
};

// Lines of NAME=value, quotes dropped. Nothing when the file holds what Python would read in its own way.
inline std::optional<std::map<std::string, std::string, std::less<>>> settings_of(std::string_view text) {
    if (!is_plain(text)) return std::nullopt;
    std::map<std::string, std::string, std::less<>> found;
    for (std::string_view line : lines(text)) {
        const std::size_t equals = line.find('=');
        if (equals == line.npos || trim_left(line).starts_with('#')) continue;
        std::string_view value = trim(line.substr(equals + 1));
        while (!value.empty() && (value.front() == '\'' || value.front() == '"')) value.remove_prefix(1);
        while (!value.empty() && (value.back() == '\'' || value.back() == '"')) value.remove_suffix(1);
        found.insert_or_assign(std::string(trim(line.substr(0, equals))), std::string(value));
    }
    return found;
}

// The first <TAG>...</TAG> in snapper's XML, its entities read.
inline std::optional<std::string> tagged(std::string_view xml, std::string_view tag) {
    const std::string open = "<" + std::string(tag) + ">", close = "</" + std::string(tag) + ">";
    const std::size_t from = xml.find(open);
    const std::size_t to = from == xml.npos ? from : xml.find(close, from + open.size());
    if (to == xml.npos) return std::string();
    std::string_view inside = xml.substr(from + open.size(), to - from - open.size());
    std::string out;
    while (!inside.empty()) {
        if (inside.starts_with("&#")) {
            const std::size_t end = inside.find(';');
            const bool hex = inside.substr(2).starts_with('x');
            const std::size_t digits = hex ? 3 : 2;
            if (end != inside.npos && end > digits && std::ranges::all_of(inside.substr(digits, end - digits), [](char c) { return hex_digit(c) >= 0; })) {
                auto code = number<long>(inside.substr(digits, end - digits), hex ? 16 : 10);
                if (!code || *code > 0x10ffff || (*code >= 0xd800 && *code < 0xe000)) return std::nullopt;
                utf8_put(out, *code);
                inside.remove_prefix(end + 1);
                continue;
            }
        }
        out += inside.front();
        inside.remove_prefix(1);
    }
    for (auto [from_, to_] : {std::pair("&lt;", "<"), std::pair("&gt;", ">"), std::pair("&quot;", "\""), std::pair("&apos;", "'"), std::pair("&amp;", "&")}) replace_all(out, from_, to_);
    return out;
}

// Seconds since 1970 of <date>2026-12-24 05:54:27</date>, the first that is one.
inline constexpr long no_date = LONG_MIN;
inline std::optional<long> date_in(std::string_view xml) {
    for (std::size_t at = 0; (at = xml.find("<date>", at)) != xml.npos;) {
        std::string_view rest = xml.substr(at += 6);
        std::array<long, 6> parts{};
        bool good = true, odd = false;
        for (std::size_t i = 0; good && i < parts.size(); ++i) {
            std::size_t n = 0;
            while (n < rest.size() && is_digit(rest[n])) ++n;
            odd = odd || n > 4;
            parts.at(i) = number<long>(rest.substr(0, std::min<std::size_t>(n, 4))).value_or(0);
            rest.remove_prefix(n);
            const std::string_view end = std::array<std::string_view, 6>{"-", "-", " ", ":", ":", "</date>"}.at(i);
            good = n && rest.starts_with(end);
            if (good) rest.remove_prefix(end.size());
        }
        if (!good) continue;
        if (odd || parts[0] < 1 || parts[1] < 1 || parts[1] > 12) return std::nullopt;
        const std::chrono::year_month_day first(std::chrono::year(static_cast<int>(parts[0])), std::chrono::month(static_cast<unsigned>(parts[1])), std::chrono::day(1));
        const long days = std::chrono::sys_days(first).time_since_epoch().count() + parts[2] - 1;
        return ((days * 24 + parts[3]) * 60 + parts[4]) * 60 + parts[5];
    }
    return no_date;
}

inline std::string unquoted(std::string_view text) {
    std::string out;
    while (!text.empty()) {
        const bool byte = text.size() > 2 && text[0] == '%' && !is_lower(text[1]) && !is_lower(text[2]) && hex_digit(text[1]) >= 0 && hex_digit(text[2]) >= 0;
        out += byte ? static_cast<char>(hex_digit(text[1]) * 16 + hex_digit(text[2])) : text.front();
        text.remove_prefix(byte ? 3 : 1);
    }
    return out;
}

// One info.xml. Nothing: Python reads this one. A point without an id: snapper is making or deleting it right now.
inline std::optional<Point> point_of(std::string_view xml, const std::string &scope, const std::string &name) {
    if (!is_text(xml) || std::ranges::any_of(xml, [](char c) { return is_control(c) && c != '\n' && c != '\t'; })) return std::nullopt;
    auto time = date_in(xml);
    if (!time) return std::nullopt;
    if (*time == no_date) return Point();
    std::map<std::string_view, std::string_view> data;
    constexpr std::string_view key = "<key>", key_end = "</key>", value = "<value>", value_end = "</value>";
    for (std::size_t at = 0; (at = xml.find(key, at)) != xml.npos;) {
        const std::size_t from = at + key.size();
        at = from;
        // The first </key> with a <value> behind it, which another <key> may stand before.
        for (std::size_t end = from; (end = xml.find(key_end, end)) != xml.npos;) {
            const std::size_t next = xml.find_first_not_of(" \t\n", end + key_end.size());
            if (next == xml.npos || !xml.substr(next).starts_with(value)) { end += key_end.size(); continue; }
            const std::size_t to = xml.find(value_end, next + value.size());
            if (to == xml.npos) break;
            data.insert_or_assign(xml.substr(from, end - from), xml.substr(next + value.size(), to - next - value.size()));
            at = to + value_end.size();
            break;
        }
    }
    auto of = [&](std::string_view what) {
        auto it = data.find(what);
        return it == data.end() ? std::string_view() : it->second;
    };
    auto description = tagged(xml, "description"), cleanup = tagged(xml, "cleanup"), type = tagged(xml, "type");
    auto number_ = number<unsigned long>(name);
    if (!description || !cleanup || !type || !number_ || name.size() > 15) return std::nullopt;
    Point p;
    p.id = scope + ":" + name;
    p.scope = scope;
    p.time = *time;
    p.number = *number_;
    p.foreign = !data.contains("entropy_kind");
    p.kind = !of("entropy_kind").empty() ? std::string(of("entropy_kind")) : *cleanup == "timeline" ? "timeline" : *type == "pre" || *type == "post" ? "update" : "manual";
    p.reason = description->empty() ? "Checkpoint" : *description;
    p.pinned = of("entropy_pinned") == "yes";
    if (!of("entropy_path").empty()) {
        p.path = unquoted(of("entropy_path"));
        if (!is_text(*p.path)) return std::nullopt;
    }
    return p;
}

struct Limits {
    long home_gib = 60, home_days = 14, home_count = 100, system_count = 10;
};
Limits limits();
// The folder SCOPE's snapshots are taken of; nothing while snapper does not know it.
std::optional<std::string> base(std::string_view scope);
// All of them, newest first.
const std::vector<Point> &every();
// The same as they are now, with those of a moment (a comparison's) when TEMPORARY.
std::vector<Point> read_points(bool temporary = false);
// Bytes the home's checkpoints alone keep from being freed, as last measured.
long used();
long used(const std::vector<Point> &points);
// Which of POINTS, newest first, the rules of clearing up drop, and why. Points into POINTS.
struct Dropped {
    const Point *point;
    std::string why;
};
std::vector<Dropped> excess(const std::vector<Point> &points);
// With other sizes than those in the file (reverse/held.cpp).
std::vector<Dropped> excess(const std::vector<Point> &points, const std::function<long(const Point &)> &size);
void excess(std::vector<Point> &&) = delete;
Json as_json(const Point &p);

}
