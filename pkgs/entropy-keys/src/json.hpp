// Author: etonedemid
// JSON, read and written. A text from outside may be anything: too deep or broken is no value, never a crash. No key, no list and no
// number of it is trusted; who asks says what kind he wants and gets nothing when it is another.
#pragma once
#include <algorithm>
#include <entropy/text.hpp>

namespace keys {

class Json {
public:
    enum class Kind : unsigned char { nothing, yes, no, number, text, list, object };
private:
    Kind is = Kind::nothing;
    std::string word;                                   // a text, or a number as it was written
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;

    class Reader {
        std::string_view rest;
        static constexpr int deepest = 64;

        void skip() {
            while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t' || rest.front() == '\n' || rest.front() == '\r')) rest.remove_prefix(1);
        }
        bool take(std::string_view what) {
            if (!rest.starts_with(what)) return false;
            rest.remove_prefix(what.size());
            return true;
        }
        static void put(std::string &out, std::uint32_t c) {
            auto byte = [&](std::uint32_t b) { out += static_cast<char>(static_cast<unsigned char>(b)); };
            if (c < 0x80) byte(c);
            else if (c < 0x800) byte(0xc0U | c >> 6U), byte(0x80U | (c & 0x3fU));
            else if (c < 0x10000) byte(0xe0U | c >> 12U), byte(0x80U | (c >> 6U & 0x3fU)), byte(0x80U | (c & 0x3fU));
            else byte(0xf0U | c >> 18U), byte(0x80U | (c >> 12U & 0x3fU)), byte(0x80U | (c >> 6U & 0x3fU)), byte(0x80U | (c & 0x3fU));
        }
        std::optional<std::uint32_t> four() {
            if (rest.size() < 4) return std::nullopt;
            auto value = entropy::number<std::uint32_t>(rest.substr(0, 4), 16);
            rest.remove_prefix(4);
            return value;
        }
        bool text(std::string &out) {
            if (!take("\"")) return false;
            for (;;) {
                std::size_t plain = 0;
                while (plain < rest.size() && rest[plain] != '"' && rest[plain] != '\\') ++plain;
                out += rest.substr(0, plain);
                rest.remove_prefix(plain);
                if (rest.empty()) return false;
                char what = rest.front();
                rest.remove_prefix(1);
                if (what == '"') return true;
                if (rest.empty()) return false;
                what = rest.front();
                rest.remove_prefix(1);
                switch (what) {
                    case '"': case '\\': case '/': out += what; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        auto c = four();
                        if (!c) return false;
                        // Two halves make one letter; half of one is none.
                        if (*c >= 0xd800 && *c < 0xdc00 && take("\\u")) {
                            auto low = four();
                            if (!low) return false;
                            c = *low >= 0xdc00 && *low < 0xe000 ? 0x10000U + ((*c - 0xd800U) << 10U) + (*low - 0xdc00U) : 0xfffdU;
                        }
                        put(out, *c >= 0xd800 && *c < 0xe000 ? 0xfffdU : *c);
                        break;
                    }
                    default: return false;
                }
            }
        }
        bool value(Json &out, int depth) {
            if (depth > deepest) return false;
            skip();
            if (rest.empty()) return false;
            if (rest.front() == '"') { out.is = Kind::text; return text(out.word); }
            if (take("null")) { out.is = Kind::nothing; return true; }
            if (take("true")) { out.is = Kind::yes; return true; }
            if (take("false")) { out.is = Kind::no; return true; }
            if (take("[")) {
                out.is = Kind::list;
                if (skip(); take("]")) return true;
                do {
                    if (!value(out.items.emplace_back(), depth + 1)) return false;
                    skip();
                } while (take(","));
                return take("]");
            }
            if (take("{")) {
                out.is = Kind::object;
                if (skip(); take("}")) return true;
                do {
                    skip();
                    auto &[name, held] = out.members.emplace_back();
                    if (!text(name)) return false;
                    if (skip(); !take(":") || !value(held, depth + 1)) return false;
                    skip();
                } while (take(","));
                return take("}");
            }
            std::size_t end = 0;
            while (end < rest.size() && (entropy::is_word(rest[end]) || rest[end] == '-' || rest[end] == '+' || rest[end] == '.')) ++end;
            out.is = Kind::number;
            out.word = rest.substr(0, end);
            rest.remove_prefix(end);
            return !out.word.empty() && (entropy::is_digit(out.word.front()) || out.word.front() == '-');
        }
    public:
        explicit Reader(std::string_view text) : rest(text) {}
        std::optional<Json> whole() {
            Json out;
            if (!value(out, 0)) return std::nullopt;
            skip();
            return rest.empty() ? std::optional(std::move(out)) : std::nullopt;
        }
    };
public:
    static std::optional<Json> read(std::string_view text) { return Reader(text).whole(); }

    [[nodiscard]] Kind kind() const { return is; }
    const std::vector<Json> &list() const && = delete;
    [[nodiscard]] const std::vector<Json> &list() const & { return items; }
    // The one of this name; of several the last, as in jq. An object that has none gives nothing.
    const Json &operator[](std::string_view) const && = delete;
    [[nodiscard]] const Json &operator[](std::string_view name) const & {
        static const Json none;
        for (auto at = members.rbegin(); at != members.rend(); ++at)
            if (at->first == name) return at->second;
        return none;
    }
    [[nodiscard]] std::string_view text() const & { return is == Kind::text ? std::string_view(word) : std::string_view(); }
    std::string_view text() const && = delete;
    [[nodiscard]] bool yes() const { return is == Kind::yes; }
    [[nodiscard]] bool no() const { return is == Kind::no; }
    template <class T> [[nodiscard]] std::optional<T> number() const { return is == Kind::number ? entropy::number<T>(word) : std::nullopt; }
};

// How long the letter at the beginning of TEXT is, and whether it is one: what is no UTF-8 is cut up as jq cuts it.
struct Letter {
    std::size_t size;
    bool good;
};
inline Letter letter(std::string_view text) {
    auto at = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    unsigned char first = at(0);
    if (first < 0x80) return {1, true};
    std::size_t size = first >= 0xc2 && first <= 0xdf ? 2 : first >= 0xe0 && first <= 0xef ? 3 : first >= 0xf0 && first <= 0xf4 ? 4 : 0;
    if (!size) return {1, false};
    if (text.size() < size) return {text.size(), false};
    std::uint32_t code = first & (0xffU >> (size + 1));
    for (std::size_t i = 1; i < size; ++i) {
        if ((at(i) & 0xc0U) != 0x80U) return {i, false};
        code = code << 6U | (at(i) & 0x3fU);
    }
    bool good = code >= (size == 2 ? 0x80U : size == 3 ? 0x800U : 0x10000U) && (code < 0xd800 || code > 0xdfff) && code <= 0x10ffff;
    return {size, good};
}
inline bool is_utf8(std::string_view text) {
    while (!text.empty()) {
        auto [size, good] = letter(text);
        if (!good) return false;
        text.remove_prefix(size);
    }
    return true;
}

// TEXT as jq writes it, with the marks around it.
inline std::string json_text(std::string_view text) {
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out = "\"";
    out.reserve(text.size() + 2);
    while (!text.empty()) {
        char c = text.front();
        auto code = static_cast<unsigned char>(c);
        if (code >= 0x80) {
            auto [size, good] = letter(text);
            out += good ? text.substr(0, size) : std::string_view("\xef\xbf\xbd");
            text.remove_prefix(size);
            continue;
        }
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (code < 0x20 || code == 0x7f) ((out += "\\u00") += digits[code >> 4U]) += digits[code & 15U];
                else out += c;
        }
        text.remove_prefix(1);
    }
    return out += '"';
}
template <class Texts> std::string json_list(const Texts &texts) {
    std::string out = "[";
    for (const auto &text : texts) {
        if (out.size() > 1) out += ',';
        out += json_text(text);
    }
    return out += ']';
}

}
