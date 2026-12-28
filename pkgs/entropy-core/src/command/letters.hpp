// Author: etonedemid
// Text the way the Python modules see it: letters, not bytes. What this does not know for sure is "nothing", and then those answer.
#pragma once
#include <entropy/text.hpp>

namespace command {
using namespace entropy;

struct Letter {
    long code;                  // -1: a byte that belongs to no letter
    std::string_view bytes;
};

// Takes the first letter off TEXT, which is not empty.
constexpr Letter next_letter(std::string_view &text) {
    auto byte = [&](std::size_t at) { return static_cast<unsigned char>(text[at]); };
    auto take = [&](long code, std::size_t size) {
        Letter out{code, text.substr(0, size)};
        text.remove_prefix(size);
        return out;
    };
    const unsigned first = byte(0);
    if (first < 0x80) return take(static_cast<long>(first), 1);
    const std::size_t more = first >= 0xc2 && first < 0xe0 ? 1 : first >= 0xe0 && first < 0xf0 ? 2 : first >= 0xf0 && first < 0xf5 ? 3 : 0;
    if (!more || text.size() <= more) return take(-1, 1);
    long code = static_cast<long>(first & (0x3fU >> more));
    for (std::size_t i = 1; i <= more; ++i) {
        if ((byte(i) & 0xc0U) != 0x80U) return take(-1, 1);
        code = code << 6 | static_cast<long>(byte(i) & 0x3fU);
    }
    if ((more == 2 && (code < 0x800 || (code >= 0xd800 && code < 0xe000))) || (more == 3 && (code < 0x10000 || code > 0x10ffff))) return take(-1, 1);
    return take(code, more + 1);
}

constexpr bool is_control(char c) { return static_cast<unsigned char>(c) < 0x20; }
constexpr bool is_ascii(std::string_view text) {
    for (char c : text) if (static_cast<unsigned char>(c) >= 0x80) return false;
    return true;
}
constexpr bool is_text(std::string_view text) {
    while (!text.empty()) if (next_letter(text).code < 0) return false;
    return true;
}
constexpr std::size_t count_letters(std::string_view text) {
    std::size_t n = 0;
    for (; !text.empty(); ++n) (void)next_letter(text);
    return n;
}

// Lines and words as every program means them: Python knows more line ends and more spaces, and turns \r into a line end. TEXT
// has none of those, and every byte of it is text.
constexpr bool is_plain(std::string_view text) {
    while (!text.empty()) {
        const long c = next_letter(text).code;
        if (c < 0 || (c < 0x20 && c != '\n' && c != '\t') || (c >= 0x7f && c <= 0xa0) || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) ||
            c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000) return false;
    }
    return true;
}

// A name safe to print: control characters and bytes that are no text shown as escapes.
inline std::string clean(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    constexpr std::string_view digits = "0123456789abcdef";
    while (!text.empty()) {
        auto [code, bytes] = next_letter(text);
        const bool bad = code < 0;
        const unsigned value = bad ? static_cast<unsigned char>(bytes.front()) : static_cast<unsigned>(code);
        if (code == '\n') out += "\\n";
        else if (code == '\r') out += "\\r";
        else if (code == '\t') out += "\\t";
        else if (bad || code < 0x20 || (code >= 0x7f && code <= 0x9f)) ((out += bad ? "\\udc" : "\\x") += digits[value >> 4U & 15U]) += digits[value & 15U];
        else out += bytes;
    }
    return out;
}

// Letters that take one column and stand on their own: Latin, Greek, Cyrillic, Armenian, dashes and quotes, currencies, arrows,
// mathematics, frames. Of the others Python's tables know the width (tests/command compares this list with them).
constexpr bool is_narrow(long c) {
    return (c >= 0 && c < 0x80) || (c > 0xa0 && c < 0x300) || (c >= 0x370 && c <= 0x482) || (c >= 0x48a && c <= 0x590) || (c >= 0x2010 && c <= 0x2027) ||
           (c >= 0x2030 && c <= 0x205e) || (c >= 0x20a0 && c <= 0x20c0) || (c >= 0x2100 && c <= 0x2319) || (c >= 0x2500 && c <= 0x25fc);
}

// How many columns TEXT takes, its colors left out.
constexpr std::optional<std::size_t> width(std::string_view text) {
    std::size_t n = 0;
    while (!text.empty()) {
        if (text.starts_with("\033[")) {
            const std::size_t end = text.find_first_not_of("0123456789;", 2);
            if (end != text.npos && text[end] == 'm') { text.remove_prefix(end + 1); continue; }
        }
        if (!is_narrow(next_letter(text).code)) return std::nullopt;
        ++n;
    }
    return n;
}

inline std::optional<std::string> cut(std::string_view text, std::size_t limit) {
    std::string whole = clean(text);
    auto wide = width(whole);
    if (!wide || *wide <= limit) return wide ? std::optional(whole) : std::nullopt;
    // Every letter here has one column.
    std::string_view rest = whole;
    std::string out;
    for (std::size_t i = 1; i < limit && !rest.empty(); ++i) out += next_letter(rest).bytes;
    return out + "…";
}

// textwrap.wrap(TEXT, WIDE) that breaks neither long words nor at hyphens. TEXT is clean and every letter of it narrow.
inline std::vector<std::string> wrap(std::string_view text, std::size_t wide) {
    std::vector<std::string_view> parts;        // words and what is between them, in turn
    while (!text.empty()) {
        const bool space = text.front() == ' ';
        const std::size_t end = space ? text.find_first_not_of(' ') : text.find(' ');
        parts.push_back(text.substr(0, end));
        text.remove_prefix(parts.back().size());
    }
    std::vector<std::string> out;
    for (std::size_t at = 0; at < parts.size();) {
        if (parts[at].front() == ' ' && !out.empty()) ++at;
        std::vector<std::string_view> line;
        for (std::size_t have = 0; at < parts.size(); ++at) {
            const std::size_t size = count_letters(parts[at]);
            if (have + size > wide && !(line.empty() && size > wide)) break;
            line.push_back(parts[at]);
            if ((have += size) > wide) { ++at; break; }
        }
        if (!line.empty() && line.back().front() == ' ') line.pop_back();
        std::string joined;
        for (auto part : line) joined += part;
        if (!line.empty()) out.push_back(std::move(joined));
    }
    return out;
}

inline std::string joined(const std::vector<std::string> &texts, std::string_view between, std::size_t from = 0) {
    std::string out;
    for (std::size_t i = from; i < texts.size(); ++i) (out += i > from ? between : std::string_view()) += texts[i];
    return out;
}

}
