// Author: etonedemid
// Which color text on a see-through bar can be read in, from samples of the wallpaper behind it (a P3 picture as text).
#pragma once
#include <entropy/text.hpp>
#include <algorithm>
#include <cmath>
#include <span>

namespace settings::contrast {

inline bool hex_color(std::string_view s) {
    return s.size() == 7 && s.front() == '#' && std::ranges::all_of(s.substr(1), [](char c) { return entropy::hex_digit(c) >= 0; });
}
inline double linear(double c) { return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
inline double luminance(double r, double g, double b) { return 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b); }
inline double color_luminance(std::string_view hex) {
    auto channel = [&](std::size_t at) { return (entropy::hex_digit(hex.at(at)) * 16 + entropy::hex_digit(hex.at(at + 1))) / 255.0; };
    return luminance(channel(1), channel(3), channel(5));
}
inline double ratio(double a, double b) { return a < b ? (b + 0.05) / (a + 0.05) : (a + 0.05) / (b + 0.05); }

// The number that TEXT begins with, or 0, as awk reads one.
inline double leading(std::string_view text) {
    double value = 0;
    std::from_chars(text.data(), std::to_address(text.end()), value, std::chars_format::fixed);
    return std::isfinite(value) ? value : 0;     // from_chars reads "nan" too
}

// "mist", FG or BG; nothing when SAMPLES say too little. SPANS are the stretches along the bar that hold widgets,
// "0.1-0.3,0.45-0.55"; UPRIGHT for a bar at the left or right.
inline std::optional<std::string> choose(std::string_view samples, std::string_view fg, std::string_view bg, std::string_view spans, bool upright) {
    if (!hex_color(fg) || !hex_color(bg)) return std::nullopt;
    std::vector<std::string_view> tokens;
    for (std::string_view line : entropy::lines(samples))
        for (std::string_view word : entropy::words(line.substr(0, line.find('#')))) {
            if (tokens.size() > 4000000) return std::nullopt;
            tokens.push_back(word);
        }
    if (tokens.size() < 7 || tokens[0] != "P3") return std::nullopt;
    const auto width = entropy::number<std::size_t>(tokens[1]), height = entropy::number<std::size_t>(tokens[2]), most = entropy::number<std::size_t>(tokens[3]);
    if (!width || !height || !most || !*width || !*height || !*most || *width > 100000 || *height > 100000 || *most > 65535) return std::nullopt;
    const std::size_t w = *width, h = *height, n = w * h;
    if (n > 1000000 || tokens.size() < 4 + n * 3) return std::nullopt;

    const double fg_light = color_luminance(fg), bg_light = color_luminance(bg), top = static_cast<double>(*most);
    std::vector<double> fg_at(n), bg_at(n);
    double fg_sum = 0, bg_sum = 0;
    for (std::size_t i = 0; i < n; ++i) {
        auto part = [&](std::size_t c) { return std::min(leading(tokens[4 + i * 3 + c]), top) / top; };
        const double light = luminance(part(0), part(1), part(2));
        fg_sum += fg_at[i] = ratio(fg_light, light);
        bg_sum += bg_at[i] = ratio(bg_light, light);
    }
    std::vector<double> fg_sorted = fg_at, bg_sorted = bg_at;
    std::ranges::sort(fg_sorted);
    std::ranges::sort(bg_sorted);
    const std::size_t p10 = n / 10, p50 = n / 2;
    const bool behind = bg_sorted.at(p10) > fg_sorted.at(p10) || (bg_sorted.at(p10) == fg_sorted.at(p10) && bg_sum > fg_sum);
    const std::vector<double> &sorted = behind ? bg_sorted : fg_sorted, &at = behind || fg == bg ? bg_at : fg_at;
    const double worst = sorted.at(p10), middle = sorted.at(p50);

    // Samples run in rows, so along a horizontal bar the major axis is x. A widget's stretch is judged in windows about a
    // clock wide, for speckle: samples the color fails on that have readable wallpaper both beside and above or below them.
    const std::size_t length = upright ? h : w, cross = upright ? w : h;
    constexpr double share = 0.03, readable = 2.3;
    const std::size_t window = std::max<std::size_t>(1, static_cast<std::size_t>(static_cast<double>(length) * 0.10 + 0.5));
    auto good = [&](std::size_t along, std::size_t across) { return at.at(upright ? along * w + across : across * w + along) >= readable; };
    bool mist = false;
    std::size_t looked = 0;
    for (std::string_view rest = spans; !rest.empty() && !mist;) {
        const std::string_view span = rest.substr(0, rest.find(','));
        rest.remove_prefix(std::min(rest.size(), span.size() + 1));
        const std::size_t dash = span.find('-');
        if (dash == std::string_view::npos || span.find('-', dash + 1) != std::string_view::npos) continue;
        const std::string_view from = span.substr(0, dash), to = span.substr(dash + 1);
        if (from.empty() || leading(to) <= leading(from) || ++looked > 200) continue;
        const double size = static_cast<double>(length);
        const double start_at = std::floor(std::clamp(leading(from) * size, 0.0, size));
        const double end_at = std::floor(std::clamp(leading(to) * size + 0.999, 0.0, size + 1)) - 1;
        if (end_at < start_at || end_at < 0) continue;
        std::size_t first = static_cast<std::size_t>(start_at), last = std::min(static_cast<std::size_t>(end_at), length - 1);
        if (first > last) continue;
        // A widget narrower than the window is judged with its surroundings.
        if (last - first + 1 < window) {
            const std::size_t middle_twice = first + last + 1;
            first = middle_twice > window ? (middle_twice - window) / 2 : 0;
            if (first + window > length) first = length - window;
            last = first + window - 1;
        }
        const std::size_t step = std::max<std::size_t>(1, window / 4);
        for (std::size_t start = first; !mist; start += step) {
            if (start + window - 1 > last) start = last + 1 - window;
            std::size_t count = 0, specks = 0;
            for (std::size_t m = start; m < start + window; ++m)
                for (std::size_t o = 0; o < cross; ++o) {
                    ++count;
                    if (good(m, o)) continue;
                    const bool beside = (m > 0 && good(m - 1, o)) || (m + 1 < length && good(m + 1, o));
                    const bool above = (o > 0 && good(m, o - 1)) || (o + 1 < cross && good(m, o + 1));
                    if (beside && above) ++specks;
                }
            if (static_cast<double>(specks) / static_cast<double>(count) >= share) mist = true;
            if (start + window - 1 >= last) break;
        }
    }
    if (mist || worst < 2.2 || (worst < 3.2 && middle < 4.5)) return "mist";
    return std::string(behind ? bg : fg);
}

}
