// Author: etonedemid
#include "screens_read.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <entropy/text.hpp>
#include <format>
#include <numeric>

using namespace entropy;

namespace panels {
namespace {

bool digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, is_digit); }
constexpr double most_pixels = 1 << 16;     // of a side; far above any screen

}

bool plain_name(std::string_view name) {
    return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) { return is_word(c) || c == '.' || c == '-'; });
}
bool is_amount(std::string_view text) {
    const std::size_t point = text.find('.');
    return text.size() <= 24 && digits(text.substr(0, point)) && (point == text.npos || digits(text.substr(point + 1)));
}
bool is_size(std::string_view text) {
    const std::size_t x = text.find('x');
    return x != text.npos && text.size() <= 24 && digits(text.substr(0, x)) && digits(text.substr(x + 1));
}
bool is_mode(std::string_view text) {
    const std::size_t at = text.find('@');
    if (!is_size(text.substr(0, at))) return false;
    if (at == text.npos) return true;
    const std::string_view rate = text.substr(at + 1);
    return !rate.empty() && rate.size() <= 24 && std::ranges::all_of(rate, [](char c) { return is_digit(c) || c == '.'; });
}
bool is_place(std::string_view text) {
    auto part = [](std::string_view s) { if (s.starts_with('-')) s.remove_prefix(1); return digits(s); };
    const std::size_t x = text.find('x');
    return x != text.npos && text.size() <= 24 && part(text.substr(0, x)) && part(text.substr(x + 1));
}
bool internal_screen(std::string_view name) { return name.starts_with("eDP-") || name.starts_with("LVDS-") || name.starts_with("DSI-"); }
std::string g6(double value) { return std::format("{:g}", value); }

std::optional<std::vector<Screen>> screens_in(std::string_view text) {
    const auto all = Json::parse(text);
    if (!all || all->type != Json::Array || all->items.size() > 64) return std::nullopt;
    std::vector<Screen> out;
    for (const Json &one : all->items) {
        if (!one.is_object()) return std::nullopt;
        Screen s;
        auto text_of_member = [&](std::string_view key) { return one[key].is_string() ? one[key].text : std::string(); };
        auto number_of = [&](std::string_view key, std::string &written) {
            const Json &v = one[key];
            if (v.type == Json::Number) written = v.text;
            const double n = v.num();
            return std::isfinite(n) && std::fabs(n) < 1e9 ? n : 0.0;
        };
        std::string unused;
        s.name = text_of_member("name");
        s.description = text_of_member("description");
        const std::string model = text_of_member("model");
        s.apple = text_of_member("make") == "Apple Computer Inc" && (model.contains("StudioDisplay") || model.contains("ProDisplayXDR") || model.contains("Studio XDR"));
        if (const Json &m = one["mirrorOf"]; m.type != Json::Null) s.mirror = m.str();
        s.x = number_of("x", unused), s.y = number_of("y", unused);
        s.width = number_of("width", s.width_text), s.height = number_of("height", s.height_text), s.scale = number_of("scale", s.scale_text);
        (void)number_of("refreshRate", s.rate_text);
        s.id = one["id"].type == Json::Number ? one["id"].integer() : -1;
        s.transform = std::clamp(one["transform"].integer(), 0L, 7L);
        s.focused = one["focused"].type == Json::Bool && one["focused"].flag;
        s.disabled = one["disabled"].type == Json::Bool && one["disabled"].flag;
        for (const Json &mode : one["availableModes"].items)
            if (mode.is_string() && mode.text.size() < 64 && s.modes.size() < 1024) s.modes.push_back(mode.text);
        out.push_back(std::move(s));
    }
    return out;
}

double clean_scale(double scale, double width, double height) {
    if (!(width >= 1 && height >= 1 && width <= most_pixels && height <= most_pixels) || !(scale > 0 && scale <= 100)) return 0;
    const long g = std::gcd(static_cast<long>(width) * 120, static_cast<long>(height) * 120);
    long k = std::clamp(static_cast<long>(scale * 120 + 0.5), 1L, g);
    while (g % k != 0) ++k;
    return static_cast<double>(k) / 120;
}

std::string scale_step(double now, double width, double height, bool up) {
    constexpr std::array<double, 6> presets{1, 1.25, 1.6, 2, 3, 4};
    struct Step {
        std::string key;
        double effective, label, off;
    };
    std::vector<Step> steps;
    for (double preset : presets) {
        const double effective = clean_scale(preset, width, height), off = std::fabs(preset - effective);
        if (effective <= 0) return {};
        const std::string key = std::format("{:.8f}", effective);
        // Several presets can come to the same scale: the closest one names it.
        if (auto at = std::ranges::find(steps, key, &Step::key); at == steps.end()) steps.push_back({key, effective, preset, off});
        else if (off < at->off) at->label = preset, at->off = off;
    }
    std::size_t best = 0;
    double nearest = 1e9;
    for (std::size_t i = 0; i < steps.size(); ++i)
        if (const double diff = std::fabs(now - steps[i].effective); diff < nearest) nearest = diff, best = i;
    const std::size_t next = up ? std::min(best + 1, steps.size() - 1) : best - (best > 0 ? 1 : 0);
    return g6(steps.at(next).label);
}

std::optional<std::string> mode_for(const std::vector<std::string> &modes, std::string_view size, std::string_view rate) {
    const auto wanted = rate.empty() ? std::optional(0.0) : number<double>(rate);
    if (!wanted) return std::nullopt;
    std::optional<double> best;
    for (std::string_view mode : modes) {
        const std::size_t at = mode.find('@');
        if (at == mode.npos || !mode.ends_with("Hz")) continue;
        const std::string_view its = mode.substr(0, at), speed = mode.substr(at + 1, mode.size() - at - 3);
        if (!is_size(its) || its != size || speed.empty() || !std::ranges::all_of(speed, [](char c) { return is_digit(c) || c == '.'; })) continue;
        const auto value = number<double>(speed);
        if (!value || !(*value > 0 && *value < 10000)) continue;
        if (!rate.empty() && !(std::fabs(*value - *wanted) < 0.01)) continue;
        if (!best || *value >= *best) best = value;
    }
    if (!best) return std::nullopt;
    return std::format("{}@{}", size, std::round(*best * 100) / 100);
}

std::vector<std::string> arrangement(const std::vector<Screen> &screens, const Resize &change) {
    struct Box {
        std::string name;
        double ox, oy, w, h, x, y;
    };
    auto logical = [](double width, double height, double scale, long turn) {
        std::pair<double, double> size{std::round(width / scale), std::round(height / scale)};
        if (turn % 2 == 1) std::swap(size.first, size.second);
        return size;
    };
    auto moved = std::ranges::find(screens, change.name, &Screen::name);
    if (moved == screens.end() || !(change.old_scale > 0) || !(change.new_scale > 0) || screens.size() > 64) return {};
    const auto was = logical(change.old_width, change.old_height, change.old_scale, moved->transform);
    const auto is = logical(change.new_width, change.new_height, change.new_scale, moved->transform);
    std::vector<Box> boxes;
    for (const Screen &s : screens) {
        if (s.mirror != "none") continue;
        const bool it = s.name == change.name;
        if (!it && !(s.scale > 0)) continue;
        const auto size = it ? is : logical(s.width, s.height, s.scale, s.transform);
        boxes.push_back({s.name, s.x, s.y, size.first, size.second, !it && s.x >= moved->x + was.first ? s.x + is.first - was.first : s.x,
                         !it && s.y >= moved->y + was.second ? s.y + is.second - was.second : s.y});
    }
    auto overlaps = [](const Box &a, const Box &b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; };
    auto piled = [&](const std::vector<Box> &r) {
        for (std::size_t i = 0; i < r.size(); ++i)
            for (std::size_t j = i + 1; j < r.size(); ++j)
                if (overlaps(r[i], r[j])) return true;
        return false;
    };
    // Every round sends one shifted screen back, so there are no more rounds than screens.
    for (std::size_t round = 0; round <= boxes.size() && piled(boxes); ++round) {
        std::optional<std::size_t> first, first_overlapping;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const Box &a = boxes[i];
            if (a.x == a.ox && a.y == a.oy) continue;
            Box back = a;
            back.x = a.ox, back.y = a.oy;
            if (!std::ranges::all_of(boxes, [&](const Box &b) { return b.name == a.name || !overlaps(back, b); })) continue;
            const bool over = std::ranges::any_of(boxes, [&](const Box &b) { return b.name != a.name && overlaps(a, b); });
            if (over && !first_overlapping) first_overlapping = i;
            if (!first) first = i;
        }
        if (!first) break;
        Box &b = boxes.at(first_overlapping.value_or(*first));
        b.x = b.ox, b.y = b.oy;
    }
    auto old = boxes;
    for (Box &b : old) b.x = b.ox, b.y = b.oy;
    if (piled(boxes) && !piled(old)) boxes = old;
    auto rank = [&](const Box &b) -> std::pair<int, double> {
        if (b.name == change.name) return {1, 0};
        if (b.x > b.ox || b.y > b.oy) return {0, -(b.ox + b.oy)};
        return {2, b.ox + b.oy};
    };
    std::ranges::stable_sort(boxes, [&](const Box &a, const Box &b) { return rank(a) < rank(b); });
    std::vector<std::string> out;
    for (const Box &b : boxes) out.push_back(std::format("{}={}x{}", b.name, b.x, b.y));
    return out;
}

std::string saved_with(std::string_view file, std::string_view identity, std::string mode, std::string place, std::string_view scale, std::string turn) {
    std::string out;
    for (std::string_view line : lines(file)) {
        std::vector<std::string_view> fields;
        for (std::string_view rest = line;;) {
            const std::size_t tab = rest.find('\t');
            fields.push_back(rest.substr(0, tab));
            if (tab == rest.npos) break;
            rest.remove_prefix(tab + 1);
        }
        if (fields.back() != identity) {
            (out += line) += '\n';
            continue;
        }
        if (mode.empty()) mode = fields.front();
        if (place.empty()) place = fields.size() > 1 ? std::string(fields[1]) : std::string();
        if (turn.empty() && fields.size() > 4) turn = fields[3];
    }
    return out + std::format("{}\t{}\t{}\t{}\t{}\n", mode, place, scale, turn, identity);
}

State state_of(const std::vector<Screen> &screens) {
    State out;
    auto name_of = [&](std::string_view mirror) -> std::string {
        for (const Screen &s : screens)
            if (std::to_string(s.id) == mirror) return s.name;
        return std::string(mirror);
    };
    bool mirrored = false;
    for (const Screen &s : screens) {
        const bool own = internal_screen(s.name);
        if (s.focused && out.focused.empty()) out.focused = s.name;
        if (own && out.internal.empty()) out.internal = s.name;
        if (!own && out.external.empty()) out.external = s.name;
        if (own && !s.disabled && out.internal_on.empty()) out.internal_on = s.name;
        if (s.mirror != "none" && !mirrored) out.mirrored = own ? name_of(s.mirror) : s.name, mirrored = true;
    }
    return out;
}

std::optional<std::string> panel_list(std::string_view monitors_all, const std::vector<std::pair<std::string, long>> &levels) {
    const auto all = Json::parse(monitors_all);
    const auto screens = screens_in(monitors_all);
    if (!all || !screens) return std::nullopt;
    Json out = Json::array();
    for (std::size_t i = 0; i < all->items.size(); ++i) {
        const Json &one = all->items[i];
        const Screen &s = screens->at(i);
        std::string mirror = s.mirror;
        if (mirror != "none")
            for (const Screen &other : *screens)
                if (std::to_string(other.id) == mirror) { mirror = other.name; break; }
        Json item = Json::object();
        item.set("name", one["name"]), item.set("make", one["make"]), item.set("model", one["model"]);
        item.set("enabled", Json(!s.disabled)), item.set("focused", Json(s.focused));
        for (std::string_view key : {"width", "height", "physicalWidth", "physicalHeight", "refreshRate", "scale", "x", "y", "transform"}) item.set(key, one[key]);
        item.set("mirrorOf", Json(mirror));
        item.set("availableModes", one["availableModes"].truthy() ? one["availableModes"] : Json::array());
        auto level = std::ranges::find(levels, s.name, &std::pair<std::string, long>::first);
        item.set("brightness", level == levels.end() ? Json() : Json(level->second));
        out.push(std::move(item));
    }
    return out.dump(false, true);
}

}
