// Author: etonedemid
#include "show.hpp"
#include <sys/mman.h>

using namespace entropy;

namespace capture {

// -- what a choice is in pixels
Box pixels_on(const Screen &screen, const Choice &choice) {
    if (!screen.shot || screen.gone) return {};
    const Box all{0, 0, screen.width(), screen.height()};
    const double sx = screen.scale_x(), sy = screen.scale_y();
    if (choice.dragged && screen.place.has(choice.from) && screen.place.has(choice.to)) {
        // The pixels under both ends, and what is between them.
        auto one = [&](Point p) { return Point{(p.x - screen.place.x) * sx, (p.y - screen.place.y) * sy}; };
        return Picker::between(one(choice.from), one(choice.to)).within(all);
    }
    const Box in = choice.place.within(screen.place);
    if (in.empty()) return {};
    auto x = [&](int at) { return static_cast<int>(std::lround((at - screen.place.x) * sx)); };
    auto y = [&](int at) { return static_cast<int>(std::lround((at - screen.place.y) * sy)); };
    return Box::between(x(in.x), y(in.y), x(in.right()), y(in.bottom())).within(all);
}
Picture picture_of(const std::list<Screen> &screens, const Choice &choice) {
    const Screen *only = nullptr;
    for (const auto &s : screens) {
        if (pixels_on(s, choice).empty()) continue;
        if (only) return part_of(screens, choice.place);
        only = &s;
    }
    return only ? part_of(*only, pixels_on(*only, choice)) : Picture();
}
std::string Show::size_of(const Choice &choice) const {
    const Picture p = picture_of(desk.screens, choice);
    return std::to_string(p.width) + "x" + std::to_string(p.height);
}

// -- the surfaces
Show::~Show() {
    for (const Object o : {seat, pointer, keyboard, touch}) desk.wire.forget(o);
    desk.screen_gone = {};
    for (auto &l : layers) drop(l);
}
void Show::prepare() {
    using namespace protocol;
    desk.screen_gone = [this](Screen &s) {
        for (auto &l : layers) if (&l.screen == &s) l.closed = true;
    };
    for (auto &s : desk.screens) if (!s.gone && !s.asleep) layer(s);
    hear_seat();
}
void Show::layer(Screen &screen) {
    using namespace protocol;
    Wire &wire = desk.wire;
    const Object compositor = desk.bind("wl_compositor", 4), shell = desk.bind("zwlr_layer_shell_v1", 4), views = desk.bind("wp_viewporter", 1), subs = desk.bind("wl_subcompositor", 1);
    if (!compositor || !shell || !views || !subs) return;
    Layer &l = layers.emplace_back(screen);
    l.base = wire.make(), l.over = wire.make();
    for (const Object s : {l.base, l.over}) wire.ask(compositor, wl_compositor::create_surface, s);
    l.base_view = wire.make(), l.over_view = wire.make();
    wire.ask(views, wp_viewporter::get_viewport, l.base_view, l.base);
    wire.ask(views, wp_viewporter::get_viewport, l.over_view, l.over);
    l.sub = wire.make();
    wire.ask(subs, wl_subcompositor::get_subsurface, l.sub, l.over, l.base);
    wire.ask(l.sub, wl_subsurface::set_desync);
    const Object nothing = wire.make();
    wire.ask(compositor, wl_compositor::create_region, nothing);
    wire.ask(l.over, wl_surface::set_input_region, nothing);
    wire.ask(nothing, wl_region::destroy);
    l.role = wire.make([this, &l](unsigned what, Words &w) {
        if (what == zwlr_layer_surface_v1::closed) { l.closed = true; return; }
        if (what != zwlr_layer_surface_v1::configure) return;
        l.serial = w.number(), l.width = std::clamp(w.whole(), 0, farthest), l.height = std::clamp(w.whole(), 0, farthest);
        desk.wire.ask(l.role, zwlr_layer_surface_v1::ack_configure, l.serial);
        if (l.shown) configured(l);
    });
    // Over everything, as large as the screen, over the bar too; and every key comes to us.
    wire.ask(shell, zwlr_layer_shell_v1::get_layer_surface, l.role, l.base, screen.output, 3U, "entropy-capture");
    wire.ask(l.role, zwlr_layer_surface_v1::set_anchor, 15U);
    wire.ask(l.role, zwlr_layer_surface_v1::set_exclusive_zone, -1);
    wire.ask(l.role, zwlr_layer_surface_v1::set_keyboard_interactivity, 1U);
    wire.ask(l.base, wl_surface::commit);
}
void Show::drop(Layer &l) {
    using namespace protocol;
    Wire &wire = desk.wire;
    if (!l.base) return;
    wire.ask(l.sub, wl_subsurface::destroy), wire.ask(l.over_view, wp_viewport::destroy), wire.ask(l.over, wl_surface::destroy);
    wire.ask(l.role, zwlr_layer_surface_v1::destroy), wire.ask(l.base_view, wp_viewport::destroy), wire.ask(l.base, wl_surface::destroy);
    for (const Object o : {l.role, l.over, l.base, l.frame}) wire.forget(o);
    for (auto &p : l.pages) wire.forget(p.buffer);
    if (under == l.base) under = 0;
    l.base = 0;
}
void Show::close() {
    for (auto &l : layers) drop(l);
    layers.clear();
    (void)desk.wire.flush(Deadline(std::chrono::milliseconds(500)));
}

void Show::configured(Layer &l) {
    using namespace protocol;
    for (const Object view : {l.base_view, l.over_view}) desk.wire.ask(view, wp_viewport::set_destination, std::max(1, l.width), std::max(1, l.height));
    desk.wire.ask(l.base, wl_surface::commit);
    l.stale = true;
}
Result<> Show::put_up(Layer &l) {
    using namespace protocol;
    Wire &wire = desk.wire;
    const Shot *shot = &*l.screen.shot;
    if (!desk.shows(shot->format->plain)) {
        auto other = plain(*shot);
        if (!other) return std::unexpected(std::move(other.error()));
        l.changed = std::move(*other);
        shot = &l.changed;
    }
    if (!l.width || !l.height) l.width = l.screen.place.w, l.height = l.screen.place.h;
    // The same memory under a name that knows no transparency: what a window leaves in there would let the desktop through.
    l.picture = desk.buffer(shot->memory, shot->width, shot->height, shot->stride, shot->format->plain);
    const int w = l.screen.width(), h = l.screen.height();
    for (std::size_t i = 0; i < 2; ++i) {
        Page &p = l.pages.at(i);
        auto memory = Memory::of(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
        if (!memory) return std::unexpected(std::move(memory.error()));
        p.memory = std::move(*memory);
        p.buffer = desk.buffer(p.memory, w, h, w * 4, argb, [&p](unsigned, Words &) { p.busy = false; });
    }
    wire.ask(l.base, wl_surface::attach, l.picture, 0, 0);
    wire.ask(l.base, wl_surface::set_buffer_transform, shot->transform);
    wire.ask(l.base, wl_surface::damage_buffer, 0, 0, shot->width, shot->height);
    l.shown = true;
    draw(l);
    configured(l);
    return {};
}

void Show::draw(Layer &l) {
    using namespace protocol;
    if (l.frame || !l.shown || l.closed) { l.stale = true; return; }
    auto page = std::ranges::find_if(l.pages, [](const Page &p) { return !p.busy; });
    if (page == l.pages.end()) { l.stale = true; return; }
    l.stale = false;
    const int w = l.screen.width(), h = l.screen.height();
    Canvas canvas(page->memory.pixels(), w, h);
    std::vector<Box> changed;
    if (mode == Mode::point) {
        const auto at = picker->pointer();
        if (l.last && l.last_lens.empty() && (!at || !l.screen.place.has(*at))) return;
        if (!page->scene) canvas.fill(canvas.all(), 0), changed.push_back(canvas.all());
        canvas.fill(page->lens, 0);
        page->lens = draw_lens(canvas, l);
        page->scene.emplace();
        changed.push_back(page->lens), changed.push_back(l.last_lens);
        l.last_lens = page->lens;
    } else {
        const int zoom = std::max(1, static_cast<int>(std::lround(l.screen.scale_x())));
        const auto choice = picker->shown();
        const Box marked = choice ? pixels_on(l.screen, *choice) : Box();
        // Its size stands once, on the screen where it ends.
        const Point corner = choice ? Point{choice->place.right() - 1.0, choice->place.bottom() - 1.0} : Point();
        const bool here = choice && (l.screen.place.has(corner) || std::ranges::none_of(layers, [&](const Layer &o) { return o.screen.place.has(corner); }));
        Scene now = scene(w, h, zoom, marked, here ? size_of(*choice) : std::string(), choice ? plain_letters(choice->name, 40) : std::string());
        if (l.last == now) return;
        paint(canvas, colors, page->scene, now, changed);
        page->scene = std::move(now);
        // The screen has the other page: what differs from that one is new to it.
        changed.clear();
        differences(l.last, *page->scene, canvas.all(), changed);
    }
    l.last = page->scene;
    Wire &wire = desk.wire;
    page->busy = true;
    wire.ask(l.over, wl_surface::attach, page->buffer, 0, 0);
    for (const Box &b : changed) if (!b.empty()) wire.ask(l.over, wl_surface::damage_buffer, b.x, b.y, b.w, b.h);
    l.frame = wire.make([this, &l](unsigned, Words &time) {
        (void)time.number();
        desk.wire.forget(std::exchange(l.frame, 0));
        if (l.stale) draw(l);
    });
    wire.ask(l.over, wl_surface::frame, l.frame);
    wire.ask(l.over, wl_surface::commit);
}
void Show::draw_all() { for (auto &l : layers) draw(l); }

// The pixels around the pointer, large, and what color the one in the middle has.
Box Show::draw_lens(Canvas &canvas, const Layer &l) {
    const auto at = picker->pointer();
    if (!at || !l.screen.place.has(*at)) return {};
    const Screen &s = l.screen;
    const int w = s.width(), h = s.height(), zoom = std::max(1, static_cast<int>(std::lround(s.scale_x())));
    const int x = std::clamp(static_cast<int>((at->x - s.place.x) * s.scale_x()), 0, w - 1), y = std::clamp(static_cast<int>((at->y - s.place.y) * s.scale_y()), 0, h - 1);
    constexpr int around = 5, count = 2 * around + 1;
    const int cell = 10 * zoom, line = 2 * zoom, row = letter_height * zoom, side = count * cell;
    Box lens{x + 20 * zoom, y + 20 * zoom, side + 2 * line, side + row + 2 * line};
    if (lens.right() > w) lens.x = x - 20 * zoom - lens.w;
    if (lens.bottom() > h) lens.y = y - 20 * zoom - lens.h;
    lens.x = std::clamp(lens.x, 0, std::max(0, w - lens.w)), lens.y = std::clamp(lens.y, 0, std::max(0, h - lens.h));
    auto color = [&](int px, int py) {
        const Color c = pixel(*s.shot, px, py);
        return 0xff000000U | static_cast<std::uint32_t>(c.r) << 16U | static_cast<std::uint32_t>(c.g) << 8U | c.b;
    };
    canvas.fill(lens, colors.text);
    canvas.fill(lens.grown(-line), colors.box);
    const Box inside = lens.grown(-line);
    for (int dy = -around; dy <= around; ++dy)
        for (int dx = -around; dx <= around; ++dx)
            if (x + dx >= 0 && y + dy >= 0 && x + dx < w && y + dy < h) canvas.fill({inside.x + (dx + around) * cell, inside.y + (dy + around) * cell, cell, cell}, color(x + dx, y + dy));
    const Box middle{inside.x + around * cell, inside.y + around * cell, cell, cell};
    for (const auto &[grow, ink] : {std::pair{line, colors.box}, std::pair{0, colors.pale}}) {
        std::vector<Box> ring;
        rest_of(middle.grown(grow + line), middle.grown(grow), ring);
        for (const Box &r : ring) canvas.fill(r, ink);
    }
    const std::uint32_t mid = color(x, y);
    canvas.fill({inside.x, inside.y + side, 2 * letter_width * zoom, row}, mid);
    canvas.letters(hex_of(mid), inside.x + 5 * letter_width * zoom / 2, inside.y + side, zoom, colors.pale);
    return lens;
}

// -- the hands
void Show::hear_seat() {
    using namespace protocol;
    seat = desk.bind("wl_seat", 5, [this](unsigned what, Words &w) {
        if (what != wl_seat::capabilities) return;
        Wire &to = desk.wire;
        const std::uint32_t can = w.number();
        if ((can & 1U) && !pointer) {
            pointer = to.make([this](unsigned say, Words &p) {
                if (say == wl_pointer::enter) {
                    const std::uint32_t serial = p.number();
                    under = p.number();
                    if (cursor) desk.wire.ask(cursor, wp_cursor_shape_device_v1::set_shape, serial, 8U);      // the crosshair
                    const Fixed x = p.fixed(), y = p.fixed();
                    moved(under, x, y);
                } else if (say == wl_pointer::leave) (void)p.number(), (void)p.number();
                else if (say == wl_pointer::motion) {
                    (void)p.number();
                    const Fixed x = p.fixed(), y = p.fixed();
                    moved(under, x, y);
                } else if (say == wl_pointer::button) {
                    (void)p.number(), (void)p.number();
                    const std::uint32_t code = p.number();
                    button(code, p.number() == 1);
                }
            });
            to.ask(seat, wl_seat::get_pointer, pointer);
            if (const Object shapes = desk.bind("wp_cursor_shape_manager_v1", 1)) to.ask(shapes, wp_cursor_shape_manager_v1::get_pointer, cursor = to.make(), pointer);
        }
        if ((can & 2U) && !keyboard) {
            keyboard = to.make([this](unsigned say, Words &k) {
                if (say == wl_keyboard::keymap) {
                    const bool text = k.number() == 1;
                    const Fd file = k.file();
                    const std::uint32_t size = k.number();
                    if (!text || !file || size < 2 || size > 8U << 20U) return;
                    // Private: whoever writes into it later writes into his own.
                    std::string all(size - 1, '\0');
                    std::size_t have = 0;
                    while (have < all.size()) {
                        const auto room = std::span(all).subspan(have);
                        const ssize_t n = ::pread(file.get(), room.data(), room.size(), static_cast<off_t>(have));
                        if (n <= 0) break;
                        have += static_cast<std::size_t>(n);
                    }
                    all.resize(have);
                    keymap = Keymap(all);
                } else if (say == wl_keyboard::key) {
                    (void)k.number(), (void)k.number();
                    const Key key = keymap.at(k.number());
                    const bool down = k.number() == 1;
                    if (!picker || key == Key::none) return;
                    if (down) did(picker->key(key, modifiers & 4U));
                    else picker->key_up(key);
                    draw_all();
                } else if (say == wl_keyboard::modifiers) {
                    (void)k.number();
                    modifiers = k.number();
                    modifiers |= k.number();
                }
            });
            to.ask(seat, wl_seat::get_keyboard, keyboard);
        }
        if ((can & 4U) && !touch) {
            touch = to.make([this](unsigned say, Words &t) {
                if (say == wl_touch::down) {
                    (void)t.number(), (void)t.number();
                    const Object on = t.number();
                    const std::int32_t id = t.whole();
                    const Fixed x = t.fixed(), y = t.fixed();
                    if (finger) return;
                    finger = id, under = on;
                    moved(on, x, y);
                    button(0x110, true);
                } else if (say == wl_touch::motion) {
                    (void)t.number();
                    const std::int32_t id = t.whole();
                    const Fixed x = t.fixed(), y = t.fixed();
                    if (finger == id) moved(under, x, y);
                } else if (say == wl_touch::up) {
                    (void)t.number(), (void)t.number();
                    if (finger != t.whole()) return;
                    finger.reset();
                    button(0x110, false);
                } else if (say == wl_touch::cancel) finger.reset();
            });
            to.ask(seat, wl_seat::get_touch, touch);
        }
    });
}
void Show::moved(Object surface, Fixed x, Fixed y) {
    auto on = std::ranges::find(layers, surface, &Layer::base);
    if (on == layers.end() || !picker) return;
    // While a button is held the first screen keeps the pointer, also beyond its edges.
    picker->move({on->screen.place.x + x.value(), on->screen.place.y + y.value()});
    draw_all();
}
void Show::button(std::uint32_t code, bool down) {
    if (!picker) return;
    const auto which = code == 0x110 ? Picker::Button::left : code == 0x111 ? Picker::Button::right : Picker::Button::other;
    did(down ? picker->press(which) : picker->release(which));
    draw_all();
}
void Show::heard(std::string_view word) {
    constexpr auto words = std::to_array<std::pair<std::string_view, Key>>({{"next", Key::tab}, {"prev", Key::back_tab}, {"left", Key::left}, {"right", Key::right}, {"up", Key::up}, {"down", Key::down}, {"take-window", Key::enter}, {"cancel", Key::escape}});
    if (word == "take-fullscreen") did(picker->take_screen());
    else if (auto at = std::ranges::find(words, word, &std::pair<std::string_view, Key>::first); at != words.end()) did(picker->key(at->second));
    draw_all();
}

Result<std::optional<Choice>> Show::pick(Picker &with, const Fd &control) {
    picker = &with;
    if (desk.locked) return std::nullopt;
    // Nothing may be put on a surface before it has its size.
    const Deadline soon(std::chrono::seconds(2));
    while (!soon.over() && std::ranges::any_of(layers, [](const Layer &l) { return !l.serial && !l.closed; }))
        if (auto more = desk.wire.turn(soon); !more) return std::unexpected(std::move(more.error()));
    for (auto &l : layers) {
        if (!l.screen.shot || l.closed || !l.serial) { drop(l); continue; }
        if (auto done = put_up(l); !done) return std::unexpected(std::move(done.error()));
    }
    std::erase_if(layers, [](const Layer &l) { return !l.base; });
    while (ended == Picker::End::no) {
        if (layers.empty() || desk.locked) return std::nullopt;
        const Deadline while_long(std::chrono::seconds(5));
        if (auto done = desk.wire.flush(while_long); !done) return std::unexpected(std::move(done.error()));
        std::array<pollfd, 2> ends{pollfd{desk.wire.fd(), POLLIN, 0}, pollfd{control.get(), POLLIN, 0}};
        if (::poll(ends.data(), ends.size(), -1) < 0 && errno != EINTR) return failed(errno, "cannot wait for the pointer");
        if (ends[1].revents) {
            std::array<char, 64> word{};
            const ssize_t n = ::recv(control.get(), word.data(), word.size(), MSG_DONTWAIT);
            if (n > 0) heard(std::string_view(word.data(), static_cast<std::size_t>(n)));
        }
        if (ends[0].revents)
            if (auto done = desk.wire.take(); !done) return std::unexpected(std::move(done.error()));
        for (auto &l : layers)
            if (l.closed) picker->lose(l.screen.name), drop(l);
        if (std::erase_if(layers, [](const Layer &l) { return !l.base; })) draw_all();
    }
    // The key that ended it, or the end of the drag, may have come with a lock.
    return desk.locked || ended == Picker::End::cancelled ? std::nullopt : picker->chosen();
}

void Show::hold(const Deadline &time) {
    using namespace protocol;
    for (auto &l : layers) desk.wire.ask(l.over, wl_surface::attach, Object(0), 0, 0), desk.wire.ask(l.over, wl_surface::commit);
    Picker none(Mode::point, {}, {}, 0);
    picker = &none;
    for (auto &l : layers) l.shown = false;
    while (!time.over() && ended != Picker::End::cancelled && !desk.locked && !layers.empty()) {
        ended = Picker::End::no;
        if (!desk.wire.turn(time)) break;
        for (auto &l : layers) if (l.closed) drop(l);
        std::erase_if(layers, [](const Layer &l) { return !l.base; });
    }
    picker = nullptr;
}

}
