// Author: etonedemid
// The compositor as we need it: its screens, and a picture of all of them at once.
#pragma once
#include "box.hpp"
#include "protocols.hpp"
#include "wire.hpp"
#include <list>
#include <map>
#include <optional>

namespace capture {

// Memory the compositor reads and writes too.
class Memory {
    entropy::Fd file;
    std::span<std::uint8_t> all;
    void drop();
public:
    Memory() = default;
    static entropy::Result<Memory> of(std::size_t size);
    Memory(Memory &&from) noexcept : file(std::move(from.file)), all(std::exchange(from.all, {})) {}
    Memory &operator=(Memory &&from) noexcept {
        if (this != &from) drop(), file = std::move(from.file), all = std::exchange(from.all, {});
        return *this;
    }
    Memory(const Memory &) = delete;
    Memory &operator=(const Memory &) = delete;
    ~Memory() { drop(); }
    [[nodiscard]] const entropy::Fd &fd() const { return file; }
    [[nodiscard]] std::span<std::uint8_t> bytes() const { return all; }
    [[nodiscard]] std::span<std::uint32_t> pixels() const;
};

// How a pixel lies in memory. The first two have numbers of their own, the others the four letters of the kernel's names.
constexpr std::uint32_t letters(char a, char b, char c, char d) {
    return static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b) << 8U | static_cast<std::uint32_t>(c) << 16U | static_cast<std::uint32_t>(d) << 24U;
}
struct Format {
    std::uint32_t code, plain;      // PLAIN: the same without transparency
    int size;                       // bytes
    enum Kind : std::uint8_t { eight, ten, half } kind;
    bool blue_first;                // in memory, or in the low bits
};
inline constexpr std::uint32_t argb = 0, xrgb = 1;
inline constexpr auto formats = std::to_array<Format>({
    {xrgb, xrgb, 4, Format::eight, true}, {argb, xrgb, 4, Format::eight, true},
    {letters('X', 'B', '2', '4'), letters('X', 'B', '2', '4'), 4, Format::eight, false}, {letters('A', 'B', '2', '4'), letters('X', 'B', '2', '4'), 4, Format::eight, false},
    {letters('X', 'R', '3', '0'), letters('X', 'R', '3', '0'), 4, Format::ten, true}, {letters('A', 'R', '3', '0'), letters('X', 'R', '3', '0'), 4, Format::ten, true},
    {letters('X', 'B', '3', '0'), letters('X', 'B', '3', '0'), 4, Format::ten, false}, {letters('A', 'B', '3', '0'), letters('X', 'B', '3', '0'), 4, Format::ten, false},
    {letters('X', 'B', '4', 'H'), letters('X', 'B', '4', 'H'), 8, Format::half, false}, {letters('A', 'B', '4', 'H'), letters('X', 'B', '4', 'H'), 8, Format::half, false},
    {letters('R', 'G', '2', '4'), letters('R', 'G', '2', '4'), 3, Format::eight, true}, {letters('B', 'G', '2', '4'), letters('B', 'G', '2', '4'), 3, Format::eight, false},
});
// The first of FORMATS that is offered: eight bits before ten, because a PNG for everybody has eight.
const Format *best(std::span<const std::uint32_t> offered);

struct Shot {
    Memory memory;
    const Format *format = nullptr;
    int width = 0, height = 0, stride = 0;      // of the buffer, turned as it is
    int transform = 0;
    bool upside_down = false;
};

struct Screen {
    std::uint32_t number = 0;       // the registry's
    Object output = 0, about = 0;
    std::string name;
    Box place;                      // in the desktop's units
    int transform = 0, scale = 1;
    int mode_width = 0, mode_height = 0;
    bool gone = false, asleep = false;
    std::optional<Shot> shot;

    // The upright picture's size, in pixels.
    [[nodiscard]] int width() const { return shot ? sideways(shot->transform) ? shot->height : shot->width : 0; }
    [[nodiscard]] int height() const { return shot ? sideways(shot->transform) ? shot->width : shot->height : 0; }
    [[nodiscard]] double scale_x() const { return place.w ? static_cast<double>(width()) / place.w : 1; }
    [[nodiscard]] double scale_y() const { return place.h ? static_cast<double>(height()) / place.h : 1; }
};

class Desk {
public:
    Wire wire;
    std::list<Screen> screens;      // what hears an event points at one: it stays where it is
    bool locked = false;
    std::function<void()> lock_changed;
    std::function<void(Screen &)> screen_gone;

    explicit Desk(Wire to) : wire(std::move(to)) {}
    Desk(const Desk &) = delete;
    Desk &operator=(const Desk &) = delete;

    // Learns what there is. SCREENS: and about them.
    entropy::Result<> begin(const entropy::Deadline &deadline, bool with_screens = true);
    // Every screen that is awake, at the same time. Screens that cannot be taken are left without a picture.
    entropy::Result<> take(const entropy::Deadline &deadline);
    // The object of this kind, 0 when the compositor has none. Always the same one.
    Object bind(const std::string &kind, std::uint32_t version, Wire::Heard heard = {});
    [[nodiscard]] bool has(const std::string &kind) const { return kinds.contains(kind); }
    // A buffer on MEMORY.
    Object buffer(const Memory &memory, int width, int height, int stride, std::uint32_t format, Wire::Heard heard = {});
    // May a buffer to be shown have this format?
    [[nodiscard]] bool shows(std::uint32_t format) const { return format == argb || format == xrgb || std::ranges::find(shown, format) != shown.end(); }
private:
    struct Kind { std::uint32_t number, version; };
    std::map<std::string, Kind> kinds;
    std::map<std::string, Object> bound;
    std::vector<std::uint32_t> shown;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> outputs;       // the numbers and versions of those that were there at first
    bool begun = false;
    Object registry = 0;
    struct Taking;
    void add_screen(std::uint32_t number, std::uint32_t version);
    void take_new(Taking &);
    void take_old(Taking &);
    bool begin_copy(Taking &);
};

}
