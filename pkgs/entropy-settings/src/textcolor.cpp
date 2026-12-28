// Author: etonedemid
// entropy-bar-text-color: the text color of a see-through bar, chosen by the wallpaper behind it.
#include "common.hpp"
#include "contrast.hpp"
#include <entropy/json.hpp>
#include <cmath>

namespace settings {
namespace {

constexpr long widest = 100000;
std::optional<std::pair<long, long>> size_of(std::string_view text) {
    const std::size_t x = text.find('x');
    if (x == std::string_view::npos) return std::nullopt;
    auto w = number<long>(text.substr(0, x)), h = number<long>(text.substr(x + 1));
    if (!w || !h || *w <= 0 || *h <= 0 || *w > widest || *h > widest) return std::nullopt;
    return std::pair{*w, *h};
}
std::optional<std::pair<long, long>> screen() {
    auto monitors = Json::parse(capture({"hyprctl", "monitors", "-j"}, seconds(5), false, 1U << 22U).text);
    if (!monitors || monitors->type != Json::Array || monitors->items.empty()) return std::nullopt;
    const Json &first = monitors->items.front();
    double w = first["width"].num(), h = first["height"].num();
    const double scale = first["scale"].type == Json::Null ? 1 : first["scale"].num();
    if ((first["transform"].integer() % 2) == 1) std::swap(w, h);
    w = std::round(w / scale), h = std::round(h / scale);
    if (!(w > 0 && h > 0 && w <= widest && h <= widest)) return std::nullopt;
    return std::pair{static_cast<long>(w), static_cast<long>(h)};
}
// Prime counts of samples that share no factor with the strip, so that fine stripes cannot fall onto one phase.
long along(long length) { return length <= 239 ? length : length % 239 ? 239 : 241; }
long across(long length) { return length <= 7 ? length : length % 7 ? 7 : length % 11 ? 11 : 5; }

}

int bar_text_color(Words words) {
    auto at = [&](std::size_t i) { return i < words.size() ? words[i] : std::string(); };
    const std::string position = words.empty() || words[0].empty() ? "top" : words[0], text = at(2), background = at(3);
    std::string path, screen_size, spans;
    for (std::size_t i = words.size() >= 4 ? 4 : 0; i < words.size();) {
        std::string *into = words[i] == "--background" ? &path : words[i] == "--screen" ? &screen_size : words[i] == "--spans" ? &spans : nullptr;
        if (!into) { ++i; continue; }
        if (i + 1 >= words.size()) return 1;
        *into = words[i + 1];
        i += 2;
    }
    auto fallback = [&] { return say(text); };
    const auto bar = number<long>(at(1));
    if (!contrast::hex_color(text) || !contrast::hex_color(background) || !bar || *bar <= 0 || *bar > widest) return fallback();
    if (position != "top" && position != "bottom" && position != "left" && position != "right") return fallback();
    if (program("magick").empty()) return fallback();
    if (path.empty()) path = real_path(home() + "/.local/state/entropy/current/background");
    if (!is_file(path)) return fallback();
    const auto size = screen_size.empty() ? screen() : size_of(screen_size);
    if (!size) return fallback();
    auto [width, height] = *size;
    long thick = *bar;
    // A canvas no wider than 1920: a 6K screen would otherwise add a full-size picture in between.
    if (width > 1920) {
        height = (height * 1920 + width - 1) / width;
        thick = (thick * 1920 + width - 1) / width;
        width = 1920;
    }
    auto two = [](long a, long b) { return std::to_string(a) + "x" + std::to_string(b); };
    const bool upright = position == "left" || position == "right";
    std::string crop, grid;
    if (upright) {
        if (position == "right" && width < thick) return fallback();
        crop = two(thick, height) + "+" + std::to_string(position == "right" ? width - thick : 0) + "+0";
        grid = two(across(thick), along(height)) + "!";
    } else {
        if (position == "bottom" && height < thick) return fallback();
        crop = two(width, thick) + "+0+" + std::to_string(position == "bottom" ? height - thick : 0);
        grid = two(along(width), across(thick)) + "!";
    }
    // The first frame only, in bounded memory and time: rather the configured color than a slow or heavy sample.
    const std::string canvas = two(width, height);
    auto got = ask({.words = {"magick", "-define", "jpeg:size=" + canvas, path + "[0]", "-auto-orient", "-scale", canvas + "^", "-gravity", "center", "-extent", canvas,
                              "-gravity", "NorthWest", "-crop", crop, "+repage", "-alpha", "off", "-colorspace", "sRGB", "-sample", grid, "-depth", "8", "-compress", "none", "ppm:-"},
                    .time = seconds(5), .environment = {"MAGICK_MEMORY_LIMIT=512MiB", "MAGICK_MAP_LIMIT=0", "MAGICK_DISK_LIMIT=0", "MAGICK_TIME_LIMIT=5", "MAGICK_THREAD_LIMIT=2"},
                    .answer = true, .limit = 8U << 20U});
    if (!got) return fallback();
    if (!std::ranges::all_of(spans, [](char c) { return is_digit(c) || c == '.' || c == ',' || c == '-'; })) spans.clear();
    auto chosen = contrast::choose(got->text, text, background, spans, upright);
    return chosen ? say(*chosen) : fallback();
}

}
