// Author: etonedemid
// Text and numbers from outside. Letters are ASCII here, whatever the locale says.
#pragma once
#include <array>
#include <charconv>
#include <concepts>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace entropy {

constexpr bool is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
constexpr bool is_digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
constexpr bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
constexpr char to_lower(char c) { return is_upper(c) ? static_cast<char>(c + ('a' - 'A')) : c; }
constexpr char to_upper(char c) { return is_lower(c) ? static_cast<char>(c - ('a' - 'A')) : c; }
constexpr bool is_word(char c) { return is_digit(c) || is_upper(c) || is_lower(c) || c == '_'; }

// 0 to 15, or -1 for what is no hex digit.
constexpr int hex_digit(char c) {
    if (is_digit(c)) return c - '0';
    c = to_lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

inline std::string lower(std::string_view text) {
    std::string out(text);
    for (char &c : out) c = to_lower(c);
    return out;
}

// What looks into a text must not outlive it. The functions below that hand out such a look take no text that is gone by the end
// of the line, words(text_of(FILE)) for one: the compiler refuses. Give the text a name first.
template <class T> concept Passing = std::same_as<T, std::string>;

template <Passing T> void trim_left(T &&) = delete;
template <Passing T> void trim(T &&) = delete;
template <Passing T> void lines(T &&) = delete;
template <Passing T> void first_line(T &&) = delete;
template <Passing T> void words(T &&) = delete;

constexpr std::string_view trim_left(std::string_view s) {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    return s;
}
constexpr std::string_view trim(std::string_view s) {
    s = trim_left(s);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}

// The lines of TEXT without their ends. They look into TEXT. A last line that is not ended counts too.
inline std::vector<std::string_view> lines(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        std::size_t end = text.find('\n');
        out.push_back(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    return out;
}
inline std::string_view first_line(std::string_view text) { return text.substr(0, text.find('\n')); }

inline std::vector<std::string_view> words(std::string_view text) {
    std::vector<std::string_view> out;
    for (text = trim_left(text); !text.empty(); text = trim_left(text)) {
        std::size_t end = 0;
        while (end < text.size() && !is_space(text[end])) ++end;
        out.push_back(text.substr(0, end));
        text.remove_prefix(end);
    }
    return out;
}

inline void replace_all(std::string &text, std::string_view from, std::string_view to) {
    if (from.empty() || !text.contains(from)) return;
    // Into a new text: moving the rest of a long one at every find takes minutes.
    std::string out;
    out.reserve(text.size());
    std::string_view rest = text;
    for (std::size_t at; (at = rest.find(from)) != std::string_view::npos; rest.remove_prefix(at + from.size())) (out += rest.substr(0, at)) += to;
    out += rest;
    text = std::move(out);
}

// The whole of TEXT as a number, or nothing: no signs, spaces or rests that a caller did not ask for, and no overflow.
template <class T> std::optional<T> number(std::string_view text, int base = 10) {
    T value{};
    const char *behind = std::to_address(text.end());
    std::from_chars_result got;
    if constexpr (std::is_floating_point_v<T>) got = std::from_chars(text.data(), behind, value);
    else got = std::from_chars(text.data(), behind, value, base);
    auto [end, error] = got;
    if (error != std::errc() || end != behind || text.empty()) return std::nullopt;
    return value;
}

inline std::string base64(std::string_view bytes) {
    constexpr std::string_view digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        std::string_view part = bytes.substr(at, 3);
        std::uint32_t bits = 0;
        for (std::size_t i = 0; i < 3; ++i) bits = bits << 8 | (i < part.size() ? static_cast<unsigned char>(part[i]) : 0U);
        for (std::size_t i = 0; i < 4; ++i) out += i <= part.size() ? digits[bits >> (18 - 6 * i) & 63U] : '=';
    }
    return out;
}

}
