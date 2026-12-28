// Author: etonedemid
// What goes over a Wayland socket: messages of whole 32-bit words in this computer's own order. The first says who, the second how long
// the message is and what it is about. Everything read here comes from outside.
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace feed {

inline constexpr std::size_t wire_head = 8, wire_most = 0xffff;

inline std::uint32_t word_at(std::string_view four) {
    std::array<char, 4> bytes{};
    four.copy(bytes.data(), bytes.size());
    return std::bit_cast<std::uint32_t>(bytes);
}

struct Message {
    std::uint32_t object = 0;
    std::uint16_t what = 0;
    std::string_view body{};    // looks into the text it was taken from
    std::size_t size = 0;       // with its head
};

enum class Cut : unsigned char { whole, more, broken };

// The first message of BYTES. "more": the rest of it is still to come.
inline Cut cut(std::string_view bytes, Message &out) {
    if (bytes.size() < wire_head) return Cut::more;
    const std::uint32_t second = word_at(bytes.substr(4, 4));
    out = {word_at(bytes.substr(0, 4)), static_cast<std::uint16_t>(second & 0xffffU), {}, second >> 16U};
    if (out.size < wire_head || out.size % 4) return Cut::broken;
    if (bytes.size() < out.size) return Cut::more;
    out.body = bytes.substr(wire_head, out.size - wire_head);
    return Cut::whole;
}

// Reads a body from front to back; nothing once it breaks off.
class Body {
    std::string_view rest;
public:
    explicit Body(std::string_view from) : rest(from) {}
    std::optional<std::uint32_t> number() {
        if (rest.size() < 4) return std::nullopt;
        const auto out = word_at(rest.substr(0, 4));
        rest.remove_prefix(4);
        return out;
    }
    // Its length counts the zero at its end, and it is filled up to a whole word.
    std::optional<std::string_view> text() {
        const auto size = number();
        if (!size || *size == 0 || *size > rest.size()) return std::nullopt;
        const std::size_t filled = (std::size_t{*size} + 3) / 4 * 4;
        if (filled > rest.size() || rest[*size - 1] != '\0') return std::nullopt;
        const auto out = rest.substr(0, *size - 1);
        rest.remove_prefix(filled);
        return out.contains('\0') ? std::nullopt : std::optional(out);
    }
};

// A message of ours, word by word.
class Request {
    std::uint32_t object;
    std::uint16_t what;
    std::string body;
    void word(std::uint32_t value) {
        const auto bytes = std::bit_cast<std::array<char, 4>>(value);
        body.append(bytes.data(), bytes.size());
    }
public:
    Request(std::uint32_t to, std::uint16_t about) : object(to), what(about) {}
    Request &&number(std::uint32_t value) && { word(value); return std::move(*this); }
    Request &&text(std::string_view value) && {
        word(static_cast<std::uint32_t>(value.size() + 1));
        body += value;
        body.append(4 - value.size() % 4, '\0');
        return std::move(*this);
    }
    [[nodiscard]] std::string bytes() && {
        const std::string rest = std::move(body);
        body.clear();
        word(object), word(static_cast<std::uint32_t>((rest.size() + wire_head) << 16U | what));
        return std::move(body) + rest;
    }
};

}
