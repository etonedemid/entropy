// Author: etonedemid
// What somebody copied, as text. Most is UTF-8; what is not gets U+FFFD where a letter is broken. Some programs offer UTF-16, with the
// mark that says so or without: that one is only taken for it when three of four units have a zero in the same half, and few in the other.
#pragma once
#include <cstdint>
#include <entropy/json.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace feed {

inline constexpr std::string_view broken_letter = "\xef\xbf\xbd";

// How many bytes a letter's first byte announces, in Perl's wider UTF-8: the old helper was Perl, and the history keeps its form.
constexpr std::size_t announced(unsigned char c) { return c < 0xc0 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : c < 0xf8 ? 4 : c < 0xfc ? 5 : c < 0xfe ? 6 : c < 0xff ? 7 : 13; }

// Halves of a pair, and the numbers that Unicode keeps free for good.
constexpr bool is_letter(long p) { return !(p >= 0xd800 && p < 0xe000) && (p & 0xfffe) != 0xfffe && !(p >= 0xfdd0 && p <= 0xfdef); }

inline std::string from_utf8(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size();) {
        const auto byte = [&](std::size_t at) { return static_cast<unsigned char>(raw[at]); };
        std::size_t plain = i;
        while (plain < raw.size() && byte(plain) < 0x80) ++plain;
        out += raw.substr(i, plain - i);
        if ((i = plain) >= raw.size()) break;
        std::size_t end = i;
        if (const long letter = utf8_next(raw, end); letter >= 0 && is_letter(letter)) { out += raw.substr(i, end - i); i = end; continue; }
        // One mark for the first byte and all that belongs to it.
        const std::size_t most = announced(byte(i));
        std::size_t size = 1;
        while (size < most && i + size < raw.size() && (byte(i + size) & 0xc0) == 0x80) ++size;
        out += broken_letter;
        i += size;
    }
    return out;
}

// Nothing when it is not UTF-16.
inline std::optional<std::string> from_utf16(std::string_view raw, bool high_first) {
    if (raw.size() % 2) return std::nullopt;
    std::string out;
    out.reserve(raw.size() / 2);
    const auto unit = [&](std::size_t at) {
        const auto a = static_cast<unsigned char>(raw[at]), b = static_cast<unsigned char>(raw[at + 1]);
        return static_cast<long>(high_first ? a << 8 | b : b << 8 | a);
    };
    for (std::size_t i = 0; i < raw.size(); i += 2) {
        long letter = unit(i);
        if (letter >= 0xdc00 && letter < 0xe000) return std::nullopt;
        if (letter >= 0xd800 && letter < 0xdc00) {
            if (i + 3 >= raw.size()) return std::nullopt;
            const long low = unit(i += 2);
            if (low < 0xdc00 || low >= 0xe000) return std::nullopt;
            letter = 0x10000 + ((letter - 0xd800) << 10) + (low - 0xdc00);
        }
        if (!is_letter(letter)) return std::nullopt;
        utf8_put(out, letter);
    }
    return out;
}

inline std::string text_from(std::string_view raw) {
    if (raw.starts_with("\xff\xfe") || raw.starts_with("\xfe\xff"))
        if (auto text = from_utf16(raw.substr(2), raw.front() == '\xfe')) return *std::move(text);
    if (raw.size() % 2 == 0 && raw.contains('\0')) {
        std::size_t even = 0, odd = 0;
        for (std::size_t i = 0; i < raw.size(); i += 2) even += raw[i] == '\0', odd += raw[i + 1] == '\0';
        const std::size_t units = raw.size() / 2;
        const bool low_first = odd * 4 >= units * 3 && even * 4 < units, high_first = even * 4 >= units * 3 && odd * 4 < units;
        if (low_first || high_first) {
            auto text = from_utf16(raw, high_first);
            const auto strange = [](char c) { return (c >= 0 && c <= 8) || (c >= 0x0e && c <= 0x1a) || (c >= 0x1c && c <= 0x1f); };
            if (text && std::ranges::none_of(*text, strange)) return *std::move(text);
        }
    }
    return from_utf8(raw);
}

}
