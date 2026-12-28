// Author: etonedemid
// The patterns that menus and keys give for a window: letters, ".", "^", "$", "\b", a sign after a backslash, and "*", "+" or "?"
// behind one of them. Capitals do not count. Anything more, or a text where jq's rules for other alphabets could decide, has no answer
// here: the script asks jq then.
#pragma once
#include <cstdint>
#include <entropy/text.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace start {

// One character of UTF-8, or nothing where the bytes are none.
inline std::optional<std::uint32_t> next_letter(std::string_view &text) {
    if (text.empty()) return std::nullopt;
    const auto first = static_cast<unsigned char>(text.front());
    const std::size_t size = first < 0x80 ? 1 : first >= 0xc2 && first < 0xe0 ? 2 : first >= 0xe0 && first < 0xf0 ? 3 : first >= 0xf0 && first < 0xf5 ? 4 : 0;
    if (!size || text.size() < size) return std::nullopt;
    std::uint32_t out = size == 1 ? first : first & (0x7fU >> size);
    for (std::size_t i = 1; i < size; ++i) {
        const auto more = static_cast<unsigned char>(text[i]);
        if ((more & 0xc0U) != 0x80) return std::nullopt;
        out = out << 6U | (more & 0x3fU);
    }
    constexpr std::array<std::uint32_t, 5> least{0, 0, 0x80, 0x800, 0x10000};
    if (out < least.at(size) || out > 0x10ffff || (out >= 0xd800 && out < 0xe000)) return std::nullopt;
    text.remove_prefix(size);
    return out;
}

class Pattern {
public:
    // Nothing for one that is not of the kind above.
    static std::optional<Pattern> of(std::string_view text) {
        Pattern out;
        while (!text.empty()) {
            const char c = text.front();
            Piece piece;
            text.remove_prefix(1);
            if (c == '^') piece.kind = Piece::begin;
            else if (c == '$') piece.kind = Piece::end;
            else if (c == '.') piece.kind = Piece::any;
            else if (c == '\\') {
                if (text.empty()) return std::nullopt;
                const char sign = text.front();
                text.remove_prefix(1);
                if (sign == 'b') piece.kind = Piece::border;
                else if (sign > ' ' && sign < '\x7f' && !entropy::is_word(sign)) piece.letter = static_cast<unsigned char>(sign);
                else return std::nullopt;
            } else if (c < ' ' || c == '\x7f' || std::string_view("()[]{}|*+?").contains(c)) return std::nullopt;     // also what is above ASCII
            else piece.letter = static_cast<unsigned char>(entropy::to_lower(c));
            if (!text.empty() && std::string_view("*+?").contains(text.front())) {
                if (piece.kind != Piece::one && piece.kind != Piece::any) return std::nullopt;
                piece.least = text.front() == '+' ? 1 : 0, piece.many = text.front() != '?';
                text.remove_prefix(1);
                if (!text.empty() && std::string_view("*+?").contains(text.front())) return std::nullopt;
            }
            out.pieces.push_back(piece);
            if (out.pieces.size() > 500) return std::nullopt;
        }
        return out;
    }
    // Is it anywhere in TEXT?
    [[nodiscard]] std::optional<bool> in(std::string_view text) const {
        std::vector<std::uint32_t> letters;
        letters.reserve(text.size());
        while (!text.empty()) {
            auto letter = next_letter(text);
            // Line ends mean something to ^, $ and "."; the others are the same as some plain letter or two when capitals do not count.
            if (!letter || *letter == '\n' || folds(*letter)) return std::nullopt;
            letters.push_back(*letter < 0x80 ? static_cast<unsigned char>(entropy::to_lower(static_cast<char>(*letter))) : *letter);
        }
        Search search{letters, pieces};
        for (std::size_t at = 0; at <= letters.size(); ++at) {
            const bool found = search.from(at, 0);
            if (search.lost) return std::nullopt;
            if (found) return true;
        }
        return false;
    }

private:
    struct Piece {
        enum Kind : unsigned char { one, any, begin, end, border };
        Kind kind = one;
        std::uint32_t letter = 0;
        unsigned least = 1;
        bool many = false;
    };
    std::vector<Piece> pieces;

    static bool folds(std::uint32_t c) {
        return c == 0xdf || c == 0x130 || c == 0x149 || c == 0x17f || c == 0x1f0 || (c >= 0x1e96 && c <= 0x1e9e) || c == 0x212a || c == 0x212b || (c >= 0xfb00 && c <= 0xfb06);
    }
    // Does it count as a part of a word?
    static std::optional<bool> word(std::uint32_t c) {
        if (c < 0x80) return entropy::is_word(static_cast<char>(c));
        if (c < 0xa0) return false;
        if (c < 0xc0) return c == 0xaa || c == 0xb5 || c == 0xba ? std::optional(true) : c == 0xb2 || c == 0xb3 || c == 0xb7 || c == 0xb9 || (c >= 0xbc && c <= 0xbe) ? std::nullopt : std::optional(false);
        if (c < 0x250) return c != 0xd7 && c != 0xf7;
        if (c >= 0x400 && c < 0x482) return true;
        if (c >= 0x48a && c < 0x530) return true;
        if ((c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x203e) || (c >= 0x2190 && c <= 0x23ff) || (c >= 0x2500 && c <= 0x27bf)) return false;
        if (c >= 0x4e00 && c <= 0x9fa5) return true;
        if ((c >= 0x3041 && c <= 0x3096) || (c >= 0x30a1 && c <= 0x30fa) || (c >= 0xac00 && c <= 0xd7a3)) return true;
        if ((c >= 0x1f300 && c <= 0x1f64f) || (c >= 0x1f680 && c <= 0x1f6c5)) return false;
        return std::nullopt;
    }

    struct Search {
        const std::vector<std::uint32_t> &letters;
        const std::vector<Piece> &pieces;
        std::size_t steps = 0;
        bool lost = false;      // too much to try, or a letter we do not know

        std::optional<bool> side(std::size_t at) const { return at < letters.size() ? word(letters[at]) : std::optional(false); }
        bool fits(const Piece &piece, std::size_t at) const { return at < letters.size() && (piece.kind == Piece::any || letters[at] == piece.letter); }
        bool from(std::size_t at, std::size_t piece) {
            for (; piece < pieces.size(); ++piece) {
                if (lost || ++steps > 200'000) { lost = true; return false; }
                const Piece &now = pieces[piece];
                if (now.kind == Piece::begin) { if (at) return false; continue; }
                if (now.kind == Piece::end) { if (at != letters.size()) return false; continue; }
                if (now.kind == Piece::border) {
                    auto before = at ? side(at - 1) : std::optional(false), after = side(at);
                    if (!before || !after) { lost = true; return false; }
                    if (*before == *after) return false;
                    continue;
                }
                if (now.least == 1 && !now.many) {
                    if (!fits(now, at)) return false;
                    ++at;
                    continue;
                }
                // As many as there are, then one less each time.
                std::size_t most = at;
                while (fits(now, most) && (now.many || most == at)) ++most, ++steps;
                for (std::size_t to = most; to + 1 > at + now.least; --to) {
                    if (from(to, piece + 1)) return true;
                    if (lost || to == at) break;
                }
                return false;
            }
            return true;
        }
    };
};

}
