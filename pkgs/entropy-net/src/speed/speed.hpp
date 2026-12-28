// Author: etonedemid
// What the speed test reads from outside and how it counts, without a socket, so that tests/safe.d/speed.cpp can try it.
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace entropy::speed {

constexpr double ramp_seconds = 2.0;                       // thrown away: TCP is still finding the line's speed
constexpr double window_seconds = 5.0;                     // what is measured
constexpr double silence_seconds = 6.0;                    // so long without a byte: there is no line
constexpr std::uint64_t data_limit = 4ULL << 30U;          // one run, which goes one way, on the wire
constexpr std::uint64_t request_bytes = 25'000'000;        // one request of one connection
constexpr int usual_connections = 8, most_connections = 16;

struct Options {
    bool up = false, json = false, version = false;
};
inline std::optional<Options> options(const std::vector<std::string> &words) {
    Options o;
    if (words.size() == 1 && words.front() == "--version") return o.version = true, o;
    if (words.empty() || words.size() > 2 || (words.front() != "down" && words.front() != "up")) return std::nullopt;
    o.up = words.front() == "up";
    if (words.size() == 2) {
        if (words.back() != "--json") return std::nullopt;
        o.json = true;
    }
    return o;
}

// Another server, for tests: http or https, a host and perhaps a path. Nothing: not one we ask.
inline std::optional<std::string> server(std::string_view given) {
    if (given.empty()) return "https://speed.cloudflare.com";
    if (given.size() > 512 || !(given.starts_with("http://") || given.starts_with("https://"))) return std::nullopt;
    for (const char c : given)
        if (static_cast<unsigned char>(c) <= ' ' || static_cast<unsigned char>(c) >= 0x7f || c == '?' || c == '#' || c == '{' || c == '}') return std::nullopt;
    while (given.ends_with('/')) given.remove_suffix(1);
    if (given.ends_with(':') || given.substr(given.find(':') + 1).empty()) return std::nullopt;
    return std::string(given);
}

inline int connections(std::string_view given) {
    int n = 0;
    const auto [end, error] = std::from_chars(given.data(), given.data() + given.size(), n);
    if (error != std::errc() || end != given.data() + given.size() || n < 1) return usual_connections;
    return std::min(n, most_connections);
}

inline double mbps(std::uint64_t bytes, double seconds) { return seconds > 0 ? static_cast<double>(bytes) * 8 / seconds / 1e6 : 0; }

// What the panel reads, one to a line: whole numbers, and one decimal for a slow line.
inline std::string figure(double value) {
    const double shown = std::clamp(value, 0.0, 1e7);
    char text[32];
    const int n = std::snprintf(text, sizeof text, shown < 9.95 ? "%.1f" : "%.0f", shown);
    return std::string(text, static_cast<std::size_t>(std::clamp(n, 0, 31)));
}

// Turns the count of bytes on the wire into a result: the ramp-up first, then the window.
class Meter {
    double began_at = -1, heard_at = 0;
    std::uint64_t base = 0, last = 0;
public:
    // AT in seconds from the start, TOTAL what has crossed the wire so far. A quarter of the limit ends the ramp-up early.
    void count(double at, std::uint64_t total) {
        if (total > last) last = total, heard_at = at;
        if (began_at < 0 && (at >= ramp_seconds || last >= data_limit / 4)) began_at = at, base = last;
    }
    [[nodiscard]] bool measuring() const { return began_at >= 0; }
    [[nodiscard]] double seconds(double at) const { return measuring() ? std::max(at - began_at, 0.0) : 0; }
    [[nodiscard]] std::uint64_t bytes() const { return measuring() ? last - base : 0; }
    [[nodiscard]] double value(double at) const { return mbps(bytes(), seconds(at)); }
    [[nodiscard]] bool silent(double at) const { return at - heard_at >= silence_seconds; }
    [[nodiscard]] bool over(double at) const { return last >= data_limit || (measuring() && at - began_at >= window_seconds); }
};

}
