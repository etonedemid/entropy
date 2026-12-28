// Author: etonedemid
// What is being picked, without a screen or a socket: the pointer and the keys go in, and what is marked comes out.
#pragma once
#include "desktop.hpp"
#include "keymap.hpp"
#include <optional>

namespace capture {

enum class Mode : std::uint8_t { smart, region, windows, point };      // point: one pixel, for the color picker

struct Target {
    Box place;
    std::string name;
    bool window = false;
};

struct Choice {
    Box place;                      // in the desktop's units
    bool dragged = false;
    Point from, to;                 // the two ends of a drag, or the point
    std::string name;               // of what stands there, for a window or a screen
    bool screen = false;
};

class Picker {
public:
    enum class End : std::uint8_t { no, taken, cancelled };
    enum class Button : std::uint8_t { left, right, other };
    static constexpr long smallest = 20;                // a drag over less was a click
    static constexpr double shake = 4;                  // so far the pointer may move before it takes over from the keys

    // WINDOWS in front first. SCREENS: where a drag can go.
    Picker(Mode what, const std::vector<Window> &windows, std::vector<Target> all_screens, std::size_t focused) : mode(what), screens(std::move(all_screens)), focus(focused) {
        std::vector<Box> covering;
        for (const auto &w : windows) {
            Target t{seen(w.place), w.name, true};
            if (t.place.empty() || targets.size() == 1000) continue;
            // One that is wholly covered cannot be pointed at, and a picture of its place would show the others.
            std::vector<Box> left{t.place}, next;
            for (const Box &c : covering) {
                next.clear();
                for (const Box &l : left) rest_of(l, c, next);
                left.swap(next);
                if (left.empty() || left.size() > 4000) break;
            }
            if (left.empty()) continue;
            covering.push_back(t.place);
            targets.push_back(std::move(t));
        }
        std::vector<std::size_t> all(targets.size());
        for (std::size_t i = 0; i < all.size(); ++i) all[i] = i;
        // As one reads: from the top, then from the left.
        std::ranges::stable_sort(all, [this](std::size_t a, std::size_t b) { return std::pair(targets[a].place.y, targets[a].place.x) < std::pair(targets[b].place.y, targets[b].place.x); });
        order = std::move(all);
    }

    void move(Point to) {
        if (by_key && here && std::hypot(to.x - here->x, to.y - here->y) < shake) return;
        by_key.reset();
        if (held && space && here) from.x += to.x - here->x, from.y += to.y - here->y;
        here = to;
    }
    End press(Button button) {
        if (button == Button::right) return End::cancelled;
        if (button != Button::left || !here) return End::no;
        by_key.reset();
        if (mode == Mode::windows) return take(marked());       // there is nothing to drag
        held = true;
        from = *here;
        return End::no;
    }
    End release(Button button) {
        if (button != Button::left || !std::exchange(held, false) || !here) return End::no;
        if (mode == Mode::point) return take(spot());
        if (dragged()) return take(drag());
        return mode == Mode::region ? End::no : take(marked());
    }
    // This screen is gone, and what stood on it.
    void lose(std::string_view screen) {
        auto at = std::ranges::find(screens, screen, &Target::name);
        if (at == screens.end()) return;
        const auto index = static_cast<std::size_t>(at - screens.begin());
        screens.erase(at);
        if (focus >= index && focus > 0) --focus;
        held = false;
        by_key.reset();
        if (here && std::ranges::none_of(screens, [this](const Target &s) { return s.place.has(*here); })) here.reset();
        for (auto &t : targets) t.place = seen(t.place);
        std::erase_if(order, [this](std::size_t i) { return targets[i].place.empty(); });
    }

    End key(Key key, bool control = false) {
        switch (key) {
            case Key::escape: return End::cancelled;
            case Key::space: space = true; return End::no;
            case Key::enter:
                if (control) return take(screen_here());
                if (mode == Mode::point) return here ? take(spot()) : End::no;
                if (held && dragged()) return take(drag());
                return take(by_key || mode != Mode::region ? marked() : target_here());
            case Key::tab: step(control ? -1 : 1); return End::no;
            case Key::back_tab: step(-1); return End::no;
            case Key::left: toward(-1, 0); return End::no;
            case Key::right: toward(1, 0); return End::no;
            case Key::up: toward(0, -1); return End::no;
            case Key::down: toward(0, 1); return End::no;
            default: return End::no;
        }
    }
    void key_up(Key key) { if (key == Key::space) space = false; }

    // Told from outside: entropy-capture-region --take-window and its like.
    End take_window() { return key(Key::enter); }
    End take_screen() { return key(Key::enter, true); }

    // What stands out from the dark now.
    [[nodiscard]] std::optional<Choice> shown() const {
        if (mode == Mode::point) return std::nullopt;
        if (held && !by_key && (dragged() || mode == Mode::region)) return dragged() ? std::optional(drag()) : std::nullopt;
        if (mode == Mode::region && !by_key) return std::nullopt;
        if (!by_key && !here) return std::nullopt;
        return marked();
    }
    [[nodiscard]] const std::optional<Choice> &chosen() const { return choice; }
    [[nodiscard]] std::optional<Point> pointer() const { return here; }
    [[nodiscard]] bool dragging() const { return held && dragged(); }

    // The units that lie between two points, both included.
    static Box between(Point a, Point b) {
        const auto x = static_cast<int>(std::floor(std::min(a.x, b.x))), y = static_cast<int>(std::floor(std::min(a.y, b.y)));
        return {x, y, static_cast<int>(std::floor(std::max(a.x, b.x))) - x + 1, static_cast<int>(std::floor(std::max(a.y, b.y))) - y + 1};
    }

private:
    Mode mode;
    std::vector<Target> targets;        // windows, in front first
    std::vector<Target> screens;
    std::size_t focus;
    std::vector<std::size_t> order;
    std::optional<Point> here;          // the pointer, in the desktop's units
    std::optional<std::size_t> by_key;  // the window the keys chose
    Point from;
    bool held = false, space = false;
    std::optional<Choice> choice;

    [[nodiscard]] Box seen(const Box &place) const {
        // The part of a window that is on a screen, or on several.
        Box out;
        for (const auto &s : screens)
            if (const Box in = place.within(s.place); !in.empty())
                out = out.empty() ? in : Box::between(std::min(out.x, in.x), std::min(out.y, in.y), std::max(out.right(), in.right()), std::max(out.bottom(), in.bottom()));
        return out;
    }
    End take(std::optional<Choice> what) {
        if (!what) return End::no;
        choice = std::move(what);
        return End::taken;
    }
    [[nodiscard]] bool dragged() const { return here && mode != Mode::point && between(from, *here).area() >= smallest; }
    [[nodiscard]] Choice drag() const { return {.place = between(from, *here), .dragged = true, .from = from, .to = *here, .name = {}}; }
    [[nodiscard]] Choice spot() const { return {.place = between(*here, *here), .dragged = true, .from = *here, .to = *here, .name = {}}; }
    static Choice whole(const Target &t) { return {.place = t.place, .from = {}, .to = {}, .name = t.name, .screen = !t.window}; }
    [[nodiscard]] std::optional<std::size_t> window_here() const {
        for (std::size_t i = 0; here && i < targets.size(); ++i)
            if (targets[i].place.has(*here)) return i;
        return std::nullopt;
    }
    [[nodiscard]] std::optional<Choice> screen_here() const {
        for (const auto &s : screens)
            if (here && s.place.has(*here)) return whole(s);
        if (focus < screens.size()) return whole(screens[focus]);
        return std::nullopt;
    }
    [[nodiscard]] std::optional<Choice> target_here() const {
        if (const auto w = window_here()) return whole(targets[*w]);
        return screen_here();
    }
    [[nodiscard]] std::optional<Choice> marked() const { return by_key ? whole(targets[*by_key]) : target_here(); }

    void choose(std::size_t target) {
        by_key = target;
        held = false;
    }
    void step(int by) {
        if (order.empty() || mode == Mode::point) return;
        const auto now = by_key ? by_key : window_here();
        const auto at = now ? std::ranges::find(order, *now) - order.begin() : by > 0 ? -1 : 0;
        const auto count = static_cast<std::ptrdiff_t>(order.size());
        choose(order[static_cast<std::size_t>((at + by + count) % count)]);
    }
    // The nearest one on that side: what lies off the straight line counts twice.
    void toward(int x, int y) {
        if (mode == Mode::point) return;
        const auto now = by_key ? by_key : window_here();
        const Point start = now ? targets[*now].place.middle() : here.value_or(focus < screens.size() ? screens[focus].place.middle() : Point());
        std::optional<std::size_t> best_one;
        double best_score = 0;
        for (const std::size_t i : order) {
            if (now && i == *now) continue;
            const Point middle = targets[i].place.middle();
            const double along = (middle.x - start.x) * x + (middle.y - start.y) * y, off = std::fabs(x ? middle.y - start.y : middle.x - start.x);
            if (along <= 0) continue;
            if (const double score = along + off * 2; !best_one || score < best_score) best_one = i, best_score = score;
        }
        if (best_one) choose(*best_one);
    }
};

}
