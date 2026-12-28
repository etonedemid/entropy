// Author: etonedemid
// Rectangles, and the eight ways a screen can be turned.
#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace capture {

struct Point {
    double x = 0, y = 0;
    bool operator==(const Point &) const = default;
};

// Whole numbers: pixels of a screen, or the units windows are placed in. The right and lower edge are the first ones outside.
struct Box {
    int x = 0, y = 0, w = 0, h = 0;
    bool operator==(const Box &) const = default;
    [[nodiscard]] bool empty() const { return w <= 0 || h <= 0; }
    [[nodiscard]] int right() const { return x + w; }
    [[nodiscard]] int bottom() const { return y + h; }
    [[nodiscard]] long area() const { return empty() ? 0 : static_cast<long>(w) * h; }
    [[nodiscard]] bool has(Point p) const { return p.x >= x && p.y >= y && p.x < right() && p.y < bottom(); }
    [[nodiscard]] Point middle() const { return {x + w / 2.0, y + h / 2.0}; }
    [[nodiscard]] Box within(const Box &o) const {
        const int l = std::max(x, o.x), t = std::max(y, o.y), r = std::min(right(), o.right()), b = std::min(bottom(), o.bottom());
        return r > l && b > t ? Box{l, t, r - l, b - t} : Box{};
    }
    [[nodiscard]] Box grown(int by) const { return {x - by, y - by, w + 2 * by, h + 2 * by}; }
    [[nodiscard]] Box moved(int by_x, int by_y) const { return {x + by_x, y + by_y, w, h}; }
    static Box between(int left, int top, int right, int bottom) { return {left, top, right - left, bottom - top}; }
    // "X,Y WxH", as slurp prints it.
    [[nodiscard]] std::string text() const {
        return std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(w) + "x" + std::to_string(h);
    }
};
// No screen, window or desktop is larger or farther out. Sums of a few such numbers fit an int.
inline constexpr int farthest = 1 << 24;
inline bool sane(const Box &b) {
    return !b.empty() && b.w <= farthest && b.h <= farthest && b.x >= -farthest && b.y >= -farthest && b.x <= farthest && b.y <= farthest;
}

// What is in FROM and not in WITHOUT: at most four boxes.
inline void rest_of(const Box &from, const Box &without, std::vector<Box> &out) {
    if (from.empty()) return;
    const Box in = from.within(without);
    if (in.empty()) { out.push_back(from); return; }
    for (const Box &b : {Box::between(from.x, from.y, from.right(), in.y), Box::between(from.x, in.bottom(), from.right(), from.bottom()),
                         Box::between(from.x, in.y, in.x, in.bottom()), Box::between(in.right(), in.y, from.right(), in.bottom())})
        if (!b.empty()) out.push_back(b);
}

// wl_output's numbers: 1, 2 and 3 are quarter turns against the clock, 4 to 7 the same after a flip from left to right.
constexpr bool sideways(int transform) { return transform & 1; }
struct Spot { int x, y; };
// Where the pixel (x, y) of the upright picture of W x H lies in a buffer that came turned.
constexpr Spot in_buffer(int transform, int x, int y, int w, int h) {
    if (transform & 4) x = w - 1 - x;
    switch (transform & 3) {
        case 1: return {y, w - 1 - x};
        case 2: return {w - 1 - x, h - 1 - y};
        case 3: return {h - 1 - y, x};
        default: return {x, y};
    }
}

}
