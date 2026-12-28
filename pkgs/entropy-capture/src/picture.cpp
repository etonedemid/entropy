// Author: etonedemid
#include "picture.hpp"
#include <cmath>
#include <thread>
#include <zlib.h>

using namespace entropy;

namespace capture {
namespace {

std::uint8_t from_ten(std::uint32_t ten) { return static_cast<std::uint8_t>((ten * 255 + 511) / 1023); }
std::uint8_t from_half(std::uint32_t bits) {
    const int exponent = static_cast<int>(bits >> 10U & 31U);
    const auto rest = static_cast<float>(bits & 1023U);
    if (bits & 0x8000U) return 0;
    if (exponent == 31) return rest > 0 ? 0 : 255;
    const float value = exponent ? std::ldexp(1024.F + rest, exponent - 25) : std::ldexp(rest, -24);
    return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.F, 1.F) * 255.F));
}
// A turned screen is walked across its rows: SPOT says where.
Color at(const Shot &shot, Spot spot) {
    const auto size = static_cast<std::size_t>(shot.format->size);
    const auto raw = shot.memory.bytes().subspan(static_cast<std::size_t>(spot.y) * static_cast<std::size_t>(shot.stride) + static_cast<std::size_t>(spot.x) * size, size);
    Color out;
    if (shot.format->kind == Format::eight) out = {raw[2], raw[1], raw[0]};
    else if (shot.format->kind == Format::ten) {
        const std::uint32_t all = raw[0] | static_cast<std::uint32_t>(raw[1]) << 8U | static_cast<std::uint32_t>(raw[2]) << 16U | static_cast<std::uint32_t>(raw[3]) << 24U;
        out = {from_ten(all >> 20U & 1023U), from_ten(all >> 10U & 1023U), from_ten(all & 1023U)};
    } else {
        auto half = [raw](std::size_t i) { return from_half(raw[2 * i] | static_cast<std::uint32_t>(raw[2 * i + 1]) << 8U); };
        out = {half(2), half(1), half(0)};
    }
    if (!shot.format->blue_first) std::swap(out.r, out.b);
    return out;
}

int upright_width(const Shot &s) { return sideways(s.transform) ? s.height : s.width; }
int upright_height(const Shot &s) { return sideways(s.transform) ? s.width : s.height; }

// -- PNG
void big(std::string &to, std::uint32_t value) {
    for (unsigned shift : {24U, 16U, 8U, 0U}) to += static_cast<char>(value >> shift & 255U);
}
// zlib takes a view of nothing, which has no address, for a wish to begin anew.
uLong checksum(uLong before, std::string_view bytes) { return bytes.empty() ? before : ::crc32_z(before, reinterpret_cast<const Bytef *>(bytes.data()), bytes.size()); }
void chunk(std::string &to, std::string_view kind, std::string_view what) {
    big(to, static_cast<std::uint32_t>(what.size()));
    (to += kind) += what;
    big(to, static_cast<std::uint32_t>(checksum(checksum(0, kind), what)));
}

// Some rows of the picture, packed by one thread: their bytes stand for themselves, so that they can be put one behind the other.
struct Strip {
    int first = 0, rows = 0;
    bool last = false, good = false;
    std::string packed;
    uLong sum = 1;
    std::size_t size = 0;
};

// The row as the difference to the one above or to the pixel before: whichever leaves less.
std::uint64_t difference(std::span<const Color> row, std::span<const Color> above, bool to_above, std::span<char> out) {
    std::uint64_t weight = 0;
    Color before;
    for (std::size_t x = 0; x < row.size(); ++x) {
        const Color now = row[x], from = to_above ? above[x] : before;
        before = now;
        const auto r = static_cast<std::uint8_t>(now.r - from.r), g = static_cast<std::uint8_t>(now.g - from.g), b = static_cast<std::uint8_t>(now.b - from.b);
        weight += static_cast<std::uint64_t>(std::min<int>(r, 256 - r) + std::min<int>(g, 256 - g) + std::min<int>(b, 256 - b));
        out[3 * x] = static_cast<char>(r), out[3 * x + 1] = static_cast<char>(g), out[3 * x + 2] = static_cast<char>(b);
    }
    return weight;
}

void pack(const Picture &picture, Strip &strip) {
    struct Packer {
        z_stream z{};
        bool begun = false;
        ~Packer() { if (begun) ::deflateEnd(&z); }
    } p;
    const auto width = static_cast<std::size_t>(picture.width);
    const std::size_t line = width * 3 + 1;
    if (::deflateInit2(&p.z, 2, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY) != Z_OK) return;
    p.begun = true;
    strip.size = line * static_cast<std::size_t>(strip.rows);
    strip.packed.resize(::deflateBound(&p.z, static_cast<uLong>(strip.size)) + 64);
    p.z.next_out = reinterpret_cast<Bytef *>(strip.packed.data());
    p.z.avail_out = static_cast<uInt>(strip.packed.size());
    std::vector<Color> row(width), above(width);
    std::string across(line, '\1'), down(line, '\2');
    if (strip.first > 0) picture.row(strip.first - 1, above);
    for (int y = strip.first; y < strip.first + strip.rows; ++y) {
        picture.row(y, row);
        const auto a = difference(row, above, false, std::span(across).subspan(1)), b = difference(row, above, true, std::span(down).subspan(1));
        std::string &best = b <= a ? down : across;
        p.z.next_in = reinterpret_cast<Bytef *>(best.data());
        p.z.avail_in = static_cast<uInt>(best.size());
        strip.sum = ::adler32_z(strip.sum, p.z.next_in, best.size());
        const bool end = y + 1 == strip.first + strip.rows;
        const int said = ::deflate(&p.z, !end ? Z_NO_FLUSH : strip.last ? Z_FINISH : Z_FULL_FLUSH);
        if (said != (end && strip.last ? Z_STREAM_END : Z_OK) || p.z.avail_in) return;
        row.swap(above);
    }
    strip.packed.resize(strip.packed.size() - p.z.avail_out);
    strip.good = true;
}

// Every ROWS of HEIGHT at once.
constexpr int most_parts = 8;
int parts_of(int height) { return std::clamp(height / 32, 1, static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1U, static_cast<unsigned>(most_parts)))); }
template <class Job> void in_parts(int height, Job job) {
    const int parts = parts_of(height);
    std::vector<std::jthread> all;
    for (int i = 1; i < parts; ++i) all.emplace_back([&job, i, parts, height] { job(i, height * i / parts, height * (i + 1) / parts); });
    job(0, 0, height / parts);
}

}

Color pixel(const Shot &shot, int x, int y) { return at(shot, in_buffer(shot.transform, x, y, upright_width(shot), upright_height(shot))); }

std::string hex_of(std::uint32_t color) {
    std::string out = "#";
    for (unsigned shift : {20U, 16U, 12U, 8U, 4U, 0U}) out += "0123456789abcdef"[color >> shift & 15U];
    return out;
}

Picture part_of(const Screen &screen, Box part) {
    const Shot &shot = *screen.shot;
    const int w = upright_width(shot), h = upright_height(shot);
    part = part.within({0, 0, w, h});
    if (shot.transform == 0 && shot.format->kind == Format::eight && shot.format->size == 4 && shot.format->blue_first)
        return {part.w, part.h, [&shot, part](int y, std::span<Color> row) {
            const auto from = shot.memory.pixels().subspan(static_cast<std::size_t>(part.y + y) * static_cast<std::size_t>(shot.stride / 4) + static_cast<std::size_t>(part.x), row.size());
            std::ranges::transform(from, row.begin(), [](std::uint32_t p) { return Color{static_cast<std::uint8_t>(p >> 16U), static_cast<std::uint8_t>(p >> 8U), static_cast<std::uint8_t>(p)}; });
        }};
    return {part.w, part.h, [&shot, part, w, h](int y, std::span<Color> row) {
        for (int x = part.x; Color &to : row) to = at(shot, in_buffer(shot.transform, x++, part.y + y, w, h));
    }};
}

Picture part_of(const std::list<Screen> &screens, const Box &place) {
    double scale = 0;
    for (const auto &s : screens)
        if (s.shot && !s.gone && !s.place.within(place).empty()) scale = std::max({scale, s.scale_x(), s.scale_y()});
    if (scale <= 0 || place.empty()) return {};
    const auto width = static_cast<int>(std::lround(place.w * scale)), height = static_cast<int>(std::lround(place.h * scale));
    return {width, height, [&screens, place, scale](int y, std::span<Color> row) {
        std::ranges::fill(row, Color());
        const double desk_y = place.y + (y + 0.5) / scale;
        for (const auto &s : screens) {
            if (!s.shot || s.gone || desk_y < s.place.y || desk_y >= s.place.bottom()) continue;
            const double sx = s.scale_x(), sy = s.scale_y();
            const int w = s.width(), h = s.height();
            // Its own pixels where they fit exactly, else between the four nearest.
            const double from_y = (desk_y - s.place.y) * sy - 0.5;
            const int top = static_cast<int>(std::floor(from_y));
            const double part_y = from_y - top;
            for (std::size_t x = 0; x < row.size(); ++x) {
                const double desk_x = place.x + (static_cast<double>(x) + 0.5) / scale;
                if (desk_x < s.place.x || desk_x >= s.place.right()) continue;
                const double from_x = (desk_x - s.place.x) * sx - 0.5;
                const int left = static_cast<int>(std::floor(from_x));
                const double part_x = from_x - left;
                auto get = [&](int px, int py) { return at(*s.shot, in_buffer(s.shot->transform, std::clamp(px, 0, w - 1), std::clamp(py, 0, h - 1), w, h)); };
                const Color a = get(left, top), b = get(left + 1, top), c = get(left, top + 1), d = get(left + 1, top + 1);
                auto mix = [&](std::uint8_t Color::*one) {
                    const double up = a.*one * (1 - part_x) + b.*one * part_x, low = c.*one * (1 - part_x) + d.*one * part_x;
                    return static_cast<std::uint8_t>(std::lround(up * (1 - part_y) + low * part_y));
                };
                row[x] = {mix(&Color::r), mix(&Color::g), mix(&Color::b)};
            }
        }
    }};
}

std::string png(const Picture &picture) {
    if (picture.width <= 0 || picture.height <= 0) return {};
    std::vector<Strip> strips(static_cast<std::size_t>(parts_of(picture.height)));
    in_parts(picture.height, [&](int i, int from, int to) {
        Strip &strip = strips.at(static_cast<std::size_t>(i));
        strip.first = from, strip.rows = to - from, strip.last = to == picture.height;
        try { pack(picture, strip); } catch (const std::bad_alloc &) { strip.good = false; }
    });
    std::size_t size = 100;
    uLong sum = 1;
    for (const auto &s : strips) {
        if (!s.good) return {};
        size += s.packed.size() + 12;
        sum = ::adler32_combine(sum, s.sum, static_cast<z_off_t>(s.size));
    }
    std::string out, head;
    out.reserve(size);
    out += "\x89PNG\r\n\x1a\n";
    big(head, static_cast<std::uint32_t>(picture.width));
    big(head, static_cast<std::uint32_t>(picture.height));
    head += std::string_view("\x08\x02\0\0\0", 5);
    chunk(out, "IHDR", head);
    strips.front().packed.insert(0, "\x78\x01");
    big(strips.back().packed, static_cast<std::uint32_t>(sum));
    for (const auto &s : strips) chunk(out, "IDAT", s.packed);
    chunk(out, "IEND", {});
    return out;
}

Result<Shot> plain(const Shot &shot) {
    Shot out;
    out.width = shot.width, out.height = shot.height, out.stride = shot.width * 4, out.transform = shot.transform, out.format = best(std::array{xrgb});
    auto memory = Memory::of(static_cast<std::size_t>(out.stride) * static_cast<std::size_t>(out.height));
    if (!memory) return std::unexpected(std::move(memory.error()));
    out.memory = std::move(*memory);
    const auto pixels = out.memory.pixels();
    in_parts(out.height, [&](int, int from, int to) {
        for (int y = from; y < to; ++y)
            for (int x = 0; x < out.width; ++x) {
                const Color c = at(shot, {x, y});
                pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)] = 0xff000000U | static_cast<std::uint32_t>(c.r) << 16U | static_cast<std::uint32_t>(c.g) << 8U | c.b;
            }
    });
    return out;
}

}
