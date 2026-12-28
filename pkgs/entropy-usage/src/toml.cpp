// Author: etonedemid
// TOML 1.0 as Python's tomllib reads it, which decides for the scripts what Codex' settings say: a file with one fault says nothing.
// Dates and times are checked and become null, nobody here asks for one.
#include "usage.hpp"
#include <algorithm>
#include <map>

using namespace entropy;

namespace usage {
namespace {

using Key = std::vector<std::string>;
struct Broken {};                                           // thrown and caught in this file only

class Toml {
    struct Mark { bool nest = false, frozen = false; };
    std::string text;
    std::size_t i = 0;
    int depth = 0;
    Json root = Json::object();
    std::map<Key, Mark> marks;
    std::vector<Key> pending;

    [[nodiscard]] char at(std::size_t k = 0) const { return i + k < text.size() ? text[i + k] : '\0'; }
    [[nodiscard]] bool end() const { return i >= text.size(); }
    [[nodiscard]] bool sees(std::string_view word) const { return std::string_view(text).substr(i).starts_with(word); }
    bool take(std::string_view word) { return sees(word) ? (i += word.size(), true) : false; }
    static void must(bool good) { if (!good) throw Broken(); }
    static bool control(char c, bool lines) { return (static_cast<unsigned char>(c) < 0x20 && c != '\t' && !(lines && c == '\n')) || c == 0x7f; }
    void blanks() { while (at() == ' ' || at() == '\t') ++i; }
    void comment() {
        if (at() != '#' || end()) return;
        for (; !end() && at() != '\n'; ++i) must(!control(at(), false));
    }
    void between() {                                        // spaces, ends of lines and comments, inside an array
        for (std::size_t before = i + 1; before != i;) {
            before = i;
            while (at() == ' ' || at() == '\t' || at() == '\n') ++i;
            comment();
        }
    }

    [[nodiscard]] bool frozen(const Key &key) const {
        for (std::size_t n = 1; n <= key.size(); ++n)
            if (const auto m = marks.find(Key(key.begin(), key.begin() + static_cast<std::ptrdiff_t>(n))); m != marks.end() && m->second.frozen) return true;
        return false;
    }
    [[nodiscard]] bool nested(const Key &key) const { const auto m = marks.find(key); return m != marks.end() && m->second.nest; }
    Json &nest(const Key &key) {
        Json *here = &root;
        for (const auto &part : key) {
            Json *next = here->find(part);
            if (!next) next = &here->set(part, Json::object());
            if (next->type == Json::Array) { must(!next->items.empty()); next = &next->items.back(); }
            must(next->is_object());
            here = next;
        }
        return *here;
    }

    std::string escape(bool lines) {
        const char c = at();
        ++i;
        constexpr std::string_view from = "bfnrt\"\\", to = "\b\f\n\r\t\"\\";
        if (const std::size_t k = from.find(c); k != std::string_view::npos) return std::string(1, to[k]);
        if (lines && (c == ' ' || c == '\t' || c == '\n')) {
            // A backslash at the end of a line takes the line's end and what space follows.
            if (c != '\n') {
                blanks();
                must(!end());
                must(take("\n"));
            }
            while (at() == ' ' || at() == '\t' || at() == '\n') ++i;
            return {};
        }
        const std::size_t size = c == 'u' ? 4 : c == 'U' ? 8 : 0;
        must(size && text.size() - i >= size);
        long p = 0;
        for (std::size_t k = 0; k < size; ++k) {
            const int digit = hex_digit(at());
            must(digit >= 0);
            p = p << 4 | digit;
            ++i;
        }
        must(p < 0xd800 || (p >= 0xe000 && p <= 0x10ffff));
        std::string out;
        utf8_put(out, p);
        return out;
    }
    std::string basic(bool lines) {
        std::string out;
        for (;;) {
            must(!end());
            const char c = at();
            if (c == '"' && !lines) { ++i; return out; }
            if (lines && take("\"\"\"")) {
                if (take("\"")) out += '"';
                if (take("\"")) out += '"';
                return out;
            }
            ++i;
            if (c == '\\') { must(!end()); out += escape(lines); continue; }
            must(!control(c, lines));
            out += c;
        }
    }
    std::string literal(bool lines) {
        std::string out;
        for (;;) {
            must(!end());
            const char c = at();
            if (c == '\'' && !lines) { ++i; return out; }
            if (lines && take("'''")) {
                if (take("'")) out += '\'';
                if (take("'")) out += '\'';
                return out;
            }
            must(!control(c, lines));
            out += c;
            ++i;
        }
    }
    Key key() {
        Key out;
        do {
            blanks();
            if (take("\"")) out.push_back(basic(false));
            else if (take("'")) out.push_back(literal(false));
            else {
                std::string part;
                for (; is_digit(at()) || is_upper(at()) || is_lower(at()) || at() == '_' || at() == '-'; ++i) part += at();
                must(!part.empty());
                out.push_back(std::move(part));
            }
            blanks();
        } while (take("."));
        must(out.size() < 200);
        return out;
    }

    // Digits with single underscores between them, from I on: how many characters.
    [[nodiscard]] std::size_t digits(std::size_t from, bool (*good)(char)) const {
        std::size_t k = from;
        const auto digit = [&](std::size_t where) { return where < text.size() && good(text[where]); };
        while (digit(k) || (k > from && k < text.size() && text[k] == '_' && digit(k - 1) && digit(k + 1))) ++k;
        return k - from;
    }
    // Two digits up to MOST.
    [[nodiscard]] bool pair(std::size_t where, int least, int most) const {
        if (where + 2 > text.size() || !is_digit(text[where]) || !is_digit(text[where + 1])) return false;
        const int n = (text[where] - '0') * 10 + (text[where + 1] - '0');
        return n >= least && n <= most;
    }
    [[nodiscard]] char letter(std::size_t where) const { return where < text.size() ? text[where] : '\0'; }
    std::size_t clock(std::size_t from) const {
        if (!pair(from, 0, 23) || letter(from + 2) != ':' || !pair(from + 3, 0, 59) || letter(from + 5) != ':' || !pair(from + 6, 0, 59)) return 0;
        std::size_t k = from + 8;
        if (letter(k) == '.' && is_digit(letter(k + 1))) for (++k; is_digit(letter(k));) ++k;
        return k - from;
    }
    bool moment_there() {
        if (const std::size_t n = clock(i)) { i += n; return true; }
        for (std::size_t k = 0; k < 4; ++k) if (!is_digit(at(k))) return false;
        if (at(4) != '-' || !pair(i + 5, 1, 12) || at(7) != '-' || !pair(i + 8, 1, 31)) return false;
        const int year = entropy::number<int>(std::string_view(text).substr(i, 4)).value_or(0), month = entropy::number<int>(std::string_view(text).substr(i + 5, 2)).value_or(0);
        const auto last = std::chrono::year(year) / std::chrono::month(static_cast<unsigned>(month)) / std::chrono::last;
        must(year > 0 && entropy::number<unsigned>(std::string_view(text).substr(i + 8, 2)).value_or(32) <= static_cast<unsigned>(last.day()));
        i += 10;
        if (at() == 'T' || at() == 't' || at() == ' ')
            if (const std::size_t n = clock(i + 1)) {
                i += n + 1;
                if (at() == 'Z' || at() == 'z') ++i;
                else if ((at() == '+' || at() == '-') && pair(i + 1, 0, 23) && at(3) == ':' && pair(i + 4, 0, 59)) i += 6;
            }
        return true;
    }
    Json number_there() {
        const auto numeral = [&](std::size_t size) {
            std::string out;
            for (char c : std::string_view(text).substr(i, size)) if (c != '_') out += c;
            i += size;
            if (out.starts_with('+')) out.erase(0, 1);
            Json n(0);
            n.text = std::move(out);
            return n;
        };
        if (at() == '0' && (at(1) == 'x' || at(1) == 'o' || at(1) == 'b')) {
            const char how = at(1);
            const std::size_t n = digits(i + 2, how == 'x' ? [](char c) { return hex_digit(c) >= 0; } : how == 'o' ? [](char c) { return c >= '0' && c <= '7'; } : [](char c) { return c == '0' || c == '1'; });
            if (n) {
                double value = 0;
                for (char c : std::string_view(text).substr(i + 2, n)) if (c != '_') value = value * (how == 'x' ? 16 : how == 'o' ? 8 : 2) + hex_digit(c);
                i += 2 + n;
                Json out(0);
                out.text = value < 9e15 ? std::to_string(static_cast<long long>(value)) : "9007199254740993";
                return out;
            }
        }
        const std::size_t sign = at() == '+' || at() == '-' ? 1 : 0;
        for (std::string_view word : {"inf", "nan"})
            if (std::string_view(text).substr(i + sign).starts_with(word)) { i += sign + 3; Json out(0); out.text = word == "nan" ? "NaN" : sign && letter(i - 4) == '-' ? "-Infinity" : "Infinity"; return out; }
        const std::size_t whole = letter(i + sign) == '0' ? 1 : digits(i + sign, is_digit_);
        must(whole > 0);
        std::size_t size = sign + whole;
        bool fraction = false;
        if (letter(i + size) == '.') if (const std::size_t n = digits(i + size + 1, is_digit_)) size += 1 + n, fraction = true;
        if (letter(i + size) == 'e' || letter(i + size) == 'E') {
            const std::size_t more = letter(i + size + 1) == '+' || letter(i + size + 1) == '-' ? 1 : 0;
            if (const std::size_t n = digits(i + size + 1 + more, is_digit_)) size += 1 + more + n, fraction = true;
        }
        (void)fraction;
        return numeral(size);
    }
    static bool is_digit_(char c) { return is_digit(c); }

    Json value() {
        must(++depth < 200 && !end());
        Json out;
        if (take("\"\"\"")) { (void)take("\n"); out = basic(true); }
        else if (take("\"")) out = basic(false);
        else if (take("'''")) { (void)take("\n"); out = literal(true); }
        else if (take("'")) out = literal(false);
        else if (take("true")) out = true;
        else if (take("false")) out = false;
        else if (take("[")) {
            out = Json::array();
            for (between(); !take("]"); between()) {
                out.push(value());
                between();
                if (take("]")) break;
                must(take(","));
            }
        } else if (take("{")) out = table();
        else if (!moment_there()) out = number_there();
        --depth;
        return out;
    }
    // {a = 1, b.c = 2}. What it says of a table is all there is of it.
    Json table() {
        Json out = Json::object();
        std::vector<Key> whole;
        blanks();
        if (take("}")) return out;
        for (;;) {
            const Key name = key();
            must(take("="));
            blanks();
            Json what = value();
            Json *here = &out;
            // Whatever is below a value that stands there whole is not to be added to.
            must(std::ranges::none_of(whole, [&](const Key &k) { return k.size() <= name.size() && std::ranges::equal(k, std::span(name).first(k.size())); }));
            for (const auto &part : std::span(name).first(name.size() - 1)) {
                Json *next = here->find(part);
                if (!next) next = &here->set(part, Json::object());
                must(next->is_object());
                here = next;
            }
            must(!here->find(name.back()));
            if (what.is_object() || what.type == Json::Array) whole.push_back(name);
            here->set(name.back(), std::move(what));
            blanks();
            if (take("}")) return out;
            must(take(","));
            blanks();
        }
    }
    void pair_there(const Key &header) {
        const Key name = key();
        must(take("="));
        blanks();
        Json what = value();
        Key whole = header;
        for (std::size_t n = 0; n + 1 < name.size(); ++n) {
            whole.push_back(name[n]);
            must(!nested(whole));
            pending.push_back(whole);
        }
        must(!frozen(whole));
        Json &in = nest(whole);
        must(!in.find(name.back()));
        whole.push_back(name.back());
        if (what.is_object() || what.type == Json::Array) marks[whole].frozen = true;
        in.set(name.back(), std::move(what));
    }
public:
    explicit Toml(std::string_view from) : text(from) { replace_all(text, "\r\n", "\n"); }
    Json read() {
        Key header;
        std::size_t pairs = 0;
        for (;;) {
            blanks();
            if (end()) return std::move(root);
            if (take("\n")) continue;
            must(++pairs < 100'000);
            if (at() == '[') {
                for (const Key &k : pending) marks[k].nest = true;
                pending.clear();
                const bool list = take("[[");
                if (!list) ++i;
                header = key();
                must(take(list ? "]]" : "]"));
                must(!frozen(header));
                if (list) {
                    std::erase_if(marks, [&](const auto &m) { return m.first.size() >= header.size() && std::ranges::equal(header, std::span(m.first).first(header.size())); });
                    marks[header].nest = true;
                    Json &in = nest(Key(header.begin(), header.end() - 1));
                    Json *all = in.find(header.back());
                    if (!all) all = &in.set(header.back(), Json::array());
                    must(all->type == Json::Array);
                    all->push(Json::object());
                } else {
                    must(!nested(header));
                    marks[header].nest = true;
                    (void)nest(header);
                }
            } else if (at() != '#') pair_there(header);
            blanks();
            comment();
            must(end() || take("\n"));
        }
    }
};

}

std::optional<Json> toml(std::string_view text) {
    if (!json_read::valid_utf8(text)) return std::nullopt;
    try {
        return Toml(text).read();
    } catch (const Broken &) {
        return std::nullopt;
    }
}

}
