// Author: etonedemid
// What Hyprland knows and Wayland does not say: where the windows are, which one lies over which, and which screen has the focus.
#pragma once
#include "box.hpp"
#include <entropy/json.hpp>

namespace capture {

struct Window {
    Box place;
    std::string name;       // of the program
};
struct Monitor {
    std::string name;
    Box place;
    bool focused = false, asleep = false;
};
struct Desktop {
    std::vector<Window> windows;        // in front first; only what is on a screen
    std::vector<Monitor> monitors;      // no mirrors: they have no place of their own
};

inline bool says_no(const Json &j) { return j.type == Json::Bool && !j.flag; }
inline Box box_of(const Json &at, const Json &size) {
    auto one = [](const Json &pair, std::size_t i) { return pair.items.size() == 2 ? static_cast<int>(std::clamp<long>(pair.items[i].integer(), -4L * farthest, 4L * farthest)) : 0; };
    return {one(at, 0), one(at, 1), one(size, 0), one(size, 1)};
}

// CLIENTS and MONITORS as `hyprctl -j` prints them.
inline Desktop desktop_of(const Json &clients, const Json &monitors) {
    Desktop out;
    struct Level { long workspace; int above; };
    std::vector<Level> shown;                       // the workspaces one sees; a special one lies over the usual
    for (const Json &m : monitors.items) {
        const std::string mirror = m["mirrorOf"].text;
        if (!mirror.empty() && mirror != "none") continue;
        if (m["disabled"].flag) continue;
        const double scale = m["scale"].num();
        if (!(scale > 0.05 && scale < 50)) continue;
        // What is no number at all (NaN) is no side either.
        auto side = [&](const char *name) { const double v = m[name].num() / scale; return v > 0 ? static_cast<int>(std::min(std::floor(v), 1.0 * farthest)) : 0; };
        Box place;
        place.x = static_cast<int>(std::clamp<long>(m["x"].integer(), -farthest, farthest)), place.y = static_cast<int>(std::clamp<long>(m["y"].integer(), -farthest, farthest));
        place.w = side("width"), place.h = side("height");
        if (m["transform"].integer() & 1) std::swap(place.w, place.h);
        if (!sane(place)) continue;
        out.monitors.push_back({m["name"].text, place, m["focused"].flag, says_no(m["dpmsStatus"])});
        shown.push_back({m["activeWorkspace"]["id"].integer(), 0});
        if (const long special = m["specialWorkspace"]["id"].integer()) shown.push_back({special, 1});
    }
    struct Found { Window window; int level; };
    std::vector<Found> found;
    for (const Json &c : clients.items) {
        const long workspace = c["workspace"]["id"].integer();
        auto on = std::ranges::find(shown, workspace, &Level::workspace);
        const Box place = box_of(c["at"], c["size"]);
        if (on == shown.end() || c["hidden"].flag || says_no(c["mapped"]) || says_no(c["visible"]) || !sane(place)) continue;
        // Tiled, floating, one that fills the screen, and those that may lie over that one.
        const bool full = c["fullscreen"].integer() > 0, over = c["pinned"].flag || c["allowedOverFullscreen"].flag;
        found.push_back({{place, c["class"].text}, on->above * 4 + (full ? 2 : !c["floating"].flag ? 0 : over ? 3 : 1)});
    }
    // Hyprland lists the one in front last.
    std::ranges::reverse(found);
    std::ranges::stable_sort(found, std::ranges::greater(), &Found::level);
    for (auto &f : found) out.windows.push_back(std::move(f.window));
    return out;
}

}
