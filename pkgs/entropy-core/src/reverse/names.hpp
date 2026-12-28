// Author: etonedemid
// Names of files as Python has them in its hands: any bytes, in the order of their letters, a byte that is no text as U+DC80 to U+DCFF.
#pragma once
#include "../command/letters.hpp"
#include <compare>
#include <optional>

namespace command {

constexpr long letter_code(std::string_view &rest) {
    const Letter letter = next_letter(rest);
    return letter.code < 0 ? 0xdc00L + static_cast<unsigned char>(letter.bytes.front()) : letter.code;
}

constexpr std::strong_ordering order_of(std::string_view a, std::string_view b) {
    auto high = [](std::string_view text, std::size_t at) { return at < text.size() && static_cast<unsigned char>(text[at]) >= 0x80; };
    std::size_t at = 0;
    while (at < a.size() && at < b.size() && a[at] == b[at]) ++at;
    // Bytes and letters agree up to 0x7f, and each of those is a letter of its own: from the last one on it is letters that count.
    std::size_t from = at;
    while (from && high(a, from - 1)) --from;
    if (from == at && !high(a, at) && !high(b, at)) {
        if (at == a.size() || at == b.size()) return a.size() <=> b.size();
        return a[at] <=> b[at];
    }
    for (a.remove_prefix(from), b.remove_prefix(from); !a.empty() && !b.empty();)
        if (const auto order = letter_code(a) <=> letter_code(b); order != 0) return order;
    return a.size() <=> b.size();
}
constexpr bool comes_before(std::string_view a, std::string_view b) { return order_of(a, b) < 0; }

// 12345 is 12,345.
inline std::string with_commas(std::size_t n) {
    std::string digits = std::to_string(n);
    for (std::size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
    return digits;
}

// json.dumps of a text.
inline std::string json_text(std::string_view text) {
    std::string out = "\"";
    auto hex = [&](long code) {
        out += "\\u";
        for (int shift : {12, 8, 4, 0}) out += std::string_view("0123456789abcdef")[static_cast<std::size_t>(code >> shift & 15)];
    };
    while (!text.empty()) {
        const long code = letter_code(text);
        if (code == '"' || code == '\\') (out += '\\') += static_cast<char>(code);
        else if (code >= 0x20 && code < 0x7f) out += static_cast<char>(code);
        else if (code == '\n') out += "\\n";
        else if (code == '\r') out += "\\r";
        else if (code == '\t') out += "\\t";
        else if (code == '\b') out += "\\b";
        else if (code == '\f') out += "\\f";
        else if (code < 0x10000) hex(code);
        else hex(0xd800 + ((code - 0x10000) >> 10)), hex(0xdc00 + ((code - 0x10000) & 0x3ff));
    }
    return out += '"';
}
// A JSON list of what EACH makes of the first MOST names.
template <class T> std::string list_of(const std::vector<T> &names, std::size_t most, auto &&each) {
    std::string out = "[";
    for (std::size_t i = 0; i < std::min(names.size(), most); ++i) (out += i ? ", " : "") += each(names[i]);
    return out += ']';
}

// -- paths, by their letters alone
inline std::string joined_path(std::string_view folder, std::string_view name) {
    std::string out(folder);
    if (name.empty()) return out;
    if (!out.ends_with('/')) out += '/';
    return out += name;
}
// The part above the last slash, "" for a name alone: os.path.dirname, for paths without a slash at the end.
template <Passing T> void above(T &&) = delete;
constexpr std::string_view above(std::string_view path) {
    const std::size_t at = path.rfind('/');
    return at == path.npos ? std::string_view() : path.substr(0, at ? at : 1);
}
template <Passing T> void last_name(T &&) = delete;
constexpr std::string_view last_name(std::string_view path) { return path.substr(path.rfind('/') + 1); }
constexpr bool is_under(std::string_view path, std::string_view folder) {
    if (folder.ends_with('/')) folder.remove_suffix(1);
    return path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/';
}
// PATH as seen from FOLDER, which it is or lies in.
template <Passing T> void seen_from(T &&, std::string_view) = delete;
constexpr std::string_view seen_from(std::string_view path, std::string_view folder) {
    if (path == folder) return ".";
    return path.substr(std::min(path.size(), folder.size() + (folder.ends_with('/') ? 0 : 1)));
}
// os.path.abspath, from the folder HERE. Nothing for a path with two slashes in front, which means something else to some.
inline std::optional<std::string> absolute(std::string_view path, std::string_view here) {
    const std::string whole = path.starts_with('/') ? std::string(path) : std::string(here) + (here.ends_with('/') ? "" : "/") + std::string(path);
    if (!whole.starts_with('/') || (whole.starts_with("//") && !whole.starts_with("///")) || whole.contains('\0')) return std::nullopt;
    std::vector<std::string_view> parts;
    for (std::string_view rest = whole; !rest.empty();) {
        const std::string_view part = rest.substr(0, rest.find('/'));
        rest.remove_prefix(std::min(rest.size(), part.size() + 1));
        if (part.empty() || part == ".") continue;
        if (part != "..") parts.push_back(part);
        else if (!parts.empty()) parts.pop_back();
    }
    std::string out;
    for (auto part : parts) (out += '/') += part;
    return out.empty() ? "/" : out;
}

// entropy_path in snapper's data: bytes that could mean something there as %XX.
inline std::string percent(std::string_view path) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string out;
    for (char c : path) {
        if ((is_word(c) && c != '_') || std::string_view("/._-~").contains(c)) { out += c; continue; }
        const auto byte = static_cast<unsigned char>(c);
        ((out += '%') += digits[byte >> 4U]) += digits[byte & 15U];
    }
    return out;
}
// What str.strip() takes away, beyond ASCII too.
constexpr bool is_blank(long c) {
    return (c >= 0x09 && c <= 0x0d) || (c >= 0x1c && c <= 0x20) || c == 0x85 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 ||
           c == 0x202f || c == 0x205f || c == 0x3000;
}
// A reason fit for snapper: one line of text, 200 letters at most.
inline std::string reason_of(std::string_view text) {
    std::string flat;
    for (bool gap = false; !text.empty();) {
        const Letter letter = next_letter(text);
        const bool bad = letter.code < 0x20 || letter.code == 0x7f;     // -1 too: a byte that is no text
        if (!bad) flat += letter.bytes;
        else if (!gap) flat += ' ';
        gap = bad;
    }
    std::string_view rest = flat;
    while (!rest.empty()) {
        std::string_view next = rest;
        if (!is_blank(next_letter(next).code)) break;
        rest = next;
    }
    std::string_view inside = rest;
    std::size_t end = 0, cut = 0, letters = 0;          // behind the last letter that is not blank, and behind the 200th
    while (!inside.empty()) {
        const bool blank = is_blank(next_letter(inside).code);
        if (++letters <= 200) cut = rest.size() - inside.size();
        if (!blank) end = rest.size() - inside.size();
    }
    const std::string out(rest.substr(0, std::min(end, cut)));
    return out.empty() ? "Checkpoint" : out;
}
// The last line of what a program said, as Python takes it.
inline std::string last_line(std::string_view text) {
    text = trim(text);
    return std::string(text.substr(text.rfind('\n') + 1));
}

}
