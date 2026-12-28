// Author: etonedemid
#include "paint.hpp"
#include <entropy/files.hpp>

using namespace entropy;

namespace capture {
namespace {
constexpr int thick = 2;            // the frame, as a letter's stroke
constexpr std::uint32_t darkness = 0xa0;

std::uint32_t seen_through(std::uint32_t color, std::uint32_t alpha) {
    auto part = [&](unsigned shift) { return ((color >> shift & 255U) * alpha + 127) / 255 << shift; };
    return alpha << 24U | part(16) | part(8) | part(0);
}
}

Look look() {
    Look out;
    const std::string palette = text_of(environment("HOME") + "/.local/state/entropy/look/palette", 1U << 16U);
    for (const auto line : lines(palette)) {
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) continue;
        const auto name = trim(line.substr(0, equals)), value = trim(line.substr(equals + 1));
        if (value.size() != 7 || value.front() != '#') continue;
        const auto color = number<std::uint32_t>(value.substr(1), 16);
        if (!color) continue;
        const std::uint32_t solid = 0xff000000U | *color;
        if (name == "box") out.box = solid;
        else if (name == "text") out.text = solid;
        else if (name == "pale") out.pale = solid;
        else if (name == "dim") out.dim = solid;
        else if (name == "hot") out.hot = solid;
        else if (name == "hot-text") out.on_hot = solid;
    }
    out.dark = seen_through(out.box, darkness);
    return out;
}

std::string plain_letters(std::string_view text, std::size_t most) {
    std::string out;
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) & 0xc0U) == 0x80U) continue;     // the rest of a letter that is no ASCII
        if (out.size() == most) break;
        out += c >= ' ' && c <= '~' ? c : '?';
    }
    return out;
}

Scene scene(int width, int height, int zoom, const Box &marked, const std::string &size, const std::string &name) {
    Scene out;
    out.zoom = zoom;
    const Box all{0, 0, width, height};
    const Box in = marked.within(all);
    if (in.empty()) return out;
    const int line = thick * zoom;
    // The frame lies outside, so that nothing of what will be taken is hidden; at the edge of the screen there is only the inside.
    out.outer = in.grown(line).within(all);
    out.inner = out.outer.grown(-line);
    if (out.inner.empty()) out.inner = {};
    auto sign = [&](const std::string &text, bool hot, bool above) {
        if (text.empty()) return;
        const int w = (static_cast<int>(text.size()) + 1) * letter_width * zoom, h = letter_height * zoom;
        if (w > width || h > height) return;
        // At the left, both: a drag ends at the right mostly, and the pointer would stand on it.
        Box b{out.outer.x, above ? out.outer.y - h : out.outer.bottom(), w, h};
        // No room there: inside.
        if (b.y < 0) b.y = out.outer.y;
        if (b.bottom() > height) b.y = out.outer.bottom() - h;
        b.x = std::clamp(b.x, 0, width - w), b.y = std::clamp(b.y, 0, height - h);
        out.signs.push_back({b, text, hot});
    };
    sign(name, true, true);
    sign(size, false, false);
    return out;
}

void differences(const std::optional<Scene> &before, const Scene &now, const Box &all, std::vector<Box> &out) {
    if (!before || before->dark != now.dark) { out.push_back(all); return; }
    if (before->inner != now.inner || before->outer != now.outer) {
        // Outside of both it stays dark, inside of both it stays clear.
        rest_of(before->outer, now.inner, out);
        rest_of(now.outer, before->inner, out);
    }
    for (const auto *signs : {&before->signs, &now.signs}) for (const auto &s : *signs) out.push_back(s.place);
}

void paint(Canvas &canvas, const Look &look, const std::optional<Scene> &before, const Scene &now, std::vector<Box> &work) {
    work.clear();
    differences(before, now, canvas.all(), work);
    std::vector<Box> parts;
    for (const Box &b : work) {
        parts.clear();
        rest_of(b, now.outer, parts);
        for (const Box &p : parts) canvas.fill(p, now.dark ? look.dark : 0);
        parts.clear();
        rest_of(b.within(now.outer), now.inner, parts);
        for (const Box &p : parts) canvas.fill(p, look.text);
        canvas.fill(b.within(now.inner), 0);
    }
    for (const auto &s : now.signs) {
        canvas.fill(s.place, s.hot ? look.hot : look.box);
        canvas.letters(s.text, s.place.x + letter_width * now.zoom / 2, s.place.y, now.zoom, s.hot ? look.on_hot : look.pale);
    }
}

}
