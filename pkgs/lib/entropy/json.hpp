// Author: etonedemid
// JSON read and written the way Python's json module does it: key order kept, NaN accepted, lone surrogates
// carried through. The warden's files are contracts with programs that already read them, and a hook's input
// can hold a half emoji that stricter parsers refuse.
#pragma once
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// One code point from UTF-8 at s[i], surrogates included (they come from \uXXXX escapes). -1 for a bad byte.
inline long utf8_next(std::string_view s, size_t &i) {
    const auto byte = [&](size_t at) { return static_cast<unsigned char>(s[at]); };
    const unsigned char c = byte(i);
    if (c < 0x80) return ++i, c;
    const size_t n = c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 0;
    if (!n || i + n >= s.size()) return ++i, -1;
    long p = c & (0x3f >> n);
    for (size_t k = 1; k <= n; k++) {
        const unsigned char d = byte(i + k);
        if ((d & 0xc0) != 0x80) return ++i, -1;
        p = p << 6 | (d & 0x3f);
    }
    if ((n == 2 && p < 0x800) || (n == 3 && (p < 0x10000 || p > 0x10ffff))) return ++i, -1;
    i += n + 1;
    return p;
}

inline void utf8_put(std::string &out, long p) {
    const auto tail = [&](int shift) { return static_cast<char>(0x80 | (p >> shift & 0x3f)); };
    if (p < 0x80) out += static_cast<char>(p);
    else if (p < 0x800) out += {static_cast<char>(0xc0 | p >> 6), tail(0)};
    else if (p < 0x10000) out += {static_cast<char>(0xe0 | p >> 12), tail(6), tail(0)};
    else out += {static_cast<char>(0xf0 | p >> 18), tail(12), tail(6), tail(0)};
}

struct Json {
    enum Type : uint8_t { Null, Bool, Number, String, Array, Object };
    Type type = Null;
    bool flag = false;
    std::string text;                   // a string's value, or a number as written
    std::vector<std::string> keys;      // of an object, beside items
    std::vector<Json> items;

    Json() = default;
    Json(bool b) : type(Bool), flag(b) {}
    Json(long long n) : type(Number), text(std::to_string(n)) {}
    Json(long n) : Json(static_cast<long long>(n)) {}
    Json(int n) : Json(static_cast<long long>(n)) {}
    Json(std::string s) : type(String), text(std::move(s)) {}
    Json(const char *s) : type(String), text(s) {}
    static Json array() { Json j; j.type = Array; return j; }
    static Json object() { Json j; j.type = Object; return j; }

    bool is_object() const { return type == Object; }
    bool is_string() const { return type == String; }
    // What Python calls an int: a bool is one, 1.0 is not.
    bool is_int() const { return type == Bool || (type == Number && text.find_first_of(".eEIN") == std::string::npos); }
    bool is_number() const { return type == Bool || type == Number; }
    // strtod, not from_chars: a number too large for a double is infinity and one too small is 0, as in Python. With the point of the C
    // locale: a Qt program takes the person's, and there 0.5 may be written 0,5.
    double num() const {
        static const locale_t plain = ::newlocale(LC_ALL_MASK, "C", static_cast<locale_t>(nullptr));
        return type == Bool ? flag : type == Number ? ::strtod_l(text.c_str(), nullptr, plain) : 0;
    }
    long integer() const { double v = num(); return std::isfinite(v) && std::fabs(v) < 9e18 ? static_cast<long>(v) : 0; }
    bool truthy() const {
        switch (type) {
        case Null: return false;
        case Bool: return flag;
        case Number: return num() != 0;
        case String: return !text.empty();
        default: return !items.empty();
        }
    }
    std::string str() const { return type == String ? text : dump(false, false); }

    const Json *find(std::string_view key) const {
        if (type == Object)
            for (size_t i = 0; i < keys.size(); i++)
                if (keys[i] == key) return &items[i];
        return nullptr;
    }
    Json *find(std::string_view key) {
        const Json *v = std::as_const(*this).find(key);
        return v ? &items[static_cast<size_t>(v - items.data())] : nullptr;
    }
    const Json &operator[](std::string_view key) const {
        static const Json none;
        const Json *v = find(key);
        return v ? *v : none;
    }
    // Replaces in place, so a key keeps its position.
    Json &set(std::string_view key, Json value) {
        type = Object;
        if (Json *v = find(key)) return *v = std::move(value);
        keys.emplace_back(key);
        items.push_back(std::move(value));
        return items.back();
    }
    bool erase(std::string_view key) {
        for (size_t i = 0; i < keys.size(); i++)
            if (keys[i] == key) {
                const auto at = static_cast<std::ptrdiff_t>(i);
                keys.erase(keys.begin() + at);
                items.erase(items.begin() + at);
                return true;
            }
        return false;
    }
    void push(Json value) { type = Array; items.push_back(std::move(value)); }

    friend bool operator==(const Json &a, const Json &b) {
        if (a.is_number() && b.is_number()) return a.num() == b.num();
        if (a.type != b.type) return false;
        if (a.type == String) return a.text == b.text;
        if (a.type == Object) {
            if (a.keys.size() != b.keys.size()) return false;
            for (size_t i = 0; i < a.keys.size(); i++) {
                const Json *v = b.keys[i] == a.keys[i] ? &b.items[i] : b.find(a.keys[i]);     // nearly always in the same order
                if (!v || !(a.items[i] == *v)) return false;
            }
            return true;
        }
        return a.items == b.items;
    }

    // ascii and !compact is json.dump's default; !ascii and compact is what the warden writes.
    static void quote(std::string &out, std::string_view s, bool ascii) {
        auto hex = [&](long p) {
            const auto digit = [&](int shift) { return "0123456789abcdef"[p >> shift & 15]; };
            out += {'\\', 'u', digit(12), digit(8), digit(4), digit(0)};
        };
        out += '"';
        for (size_t i = 0; i < s.size();) {
            size_t at = i;
            long p = utf8_next(s, i);
            if (p < 0) p = ascii ? 0xdc00 + static_cast<unsigned char>(s[at]) : 0xfffd;
            if (p == '"' || p == '\\') out += {'\\', static_cast<char>(p)};
            else if (p == '\n') out += "\\n";
            else if (p == '\r') out += "\\r";
            else if (p == '\t') out += "\\t";
            else if (p == '\b') out += "\\b";
            else if (p == '\f') out += "\\f";
            else if (p < 0x20 || (ascii && p == 0x7f)) hex(p);
            else if (p >= 0xd800 && p < 0xe000) hex(p);
            else if (ascii && p > 0x7f) {
                if (p < 0x10000) hex(p);
                else hex(0xd800 + ((p - 0x10000) >> 10)), hex(0xdc00 + ((p - 0x10000) & 0x3ff));
            } else utf8_put(out, p);
        }
        out += '"';
    }

    void write(std::string &out, bool ascii, bool compact) const {
        switch (type) {
        case Null: out += "null"; break;
        case Bool: out += flag ? "true" : "false"; break;
        case Number: out += text; break;
        case String: quote(out, text, ascii); break;
        default:
            out += type == Array ? '[' : '{';
            for (size_t i = 0; i < items.size(); i++) {
                if (i) out += compact ? "," : ", ";
                if (type == Object) quote(out, keys[i], ascii), out += compact ? ":" : ": ";
                items[i].write(out, ascii, compact);
            }
            out += type == Array ? ']' : '}';
        }
    }
    std::string dump(bool ascii, bool compact) const {
        std::string out;
        write(out, ascii, compact);
        return out;
    }

    // Nothing when S is not JSON, or holds more values than MOST. With ONLY, an object's other keys are checked and not kept.
    static constexpr size_t MOST = 200'000;     // a value takes 88 bytes, and "[]," is three of text
    static std::optional<Json> parse(std::string_view s, std::initializer_list<std::string_view> only = {});
};

namespace json_read {
struct Reader {
    std::string_view s;
    std::initializer_list<std::string_view> only = {};
    size_t i = 0, values = 0;
    int depth = 0;

    bool at(char c) const { return i < s.size() && s[i] == c; }
    void space() { while (at(' ') || at('\t') || at('\n') || at('\r')) i++; }
    bool take(char c) { space(); return at(c) ? (i++, true) : false; }
    bool word(std::string_view w) { return s.substr(i).starts_with(w) ? (i += w.size(), true) : false; }

    bool hex4(long &p) {
        const std::string_view four = s.substr(i, 4);
        if (four.size() < 4 || four[0] == '-') return false;
        const auto [end, err] = std::from_chars(four.begin(), four.end(), p, 16);
        if (err != std::errc() || end != four.end()) return false;
        i += 4;
        return true;
    }

    // What is read goes to OUT, V and the like; with nullptr it is only checked.
    bool string(std::string *out) {
        if (!take('"')) return false;
        while (i < s.size()) {
            const size_t plain = i;
            while (i < s.size() && s[i] != '"' && s[i] != '\\' && static_cast<unsigned char>(s[i]) >= 0x20) i++;
            if (out) out->append(s.substr(plain, i - plain));
            if (i >= s.size() || static_cast<unsigned char>(s[i]) < 0x20) return false;
            if (s[i++] == '"') return true;
            if (i >= s.size()) return false;
            const char e = s[i++];
            if (e == 'u') {
                long p = 0, low = 0;
                if (!hex4(p)) return false;
                if (p >= 0xd800 && p < 0xdc00 && s.substr(i).starts_with("\\u")) {
                    const size_t back = i;
                    i += 2;
                    if (!hex4(low)) return false;
                    if (low >= 0xdc00 && low < 0xe000) p = 0x10000 + ((p - 0xd800) << 10) + (low - 0xdc00);
                    else i = back;
                }
                if (out) utf8_put(*out, p);
                continue;
            }
            constexpr std::string_view from = "\"\\/bfnrt", to = "\"\\/\b\f\n\r\t";
            const size_t found = from.find(e);
            if (found == from.npos) return false;
            if (out) *out += to[found];
        }
        return false;
    }

    bool digits() {
        const size_t start = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') i++;
        return i > start;
    }

    // Looking for a key again at every key would take the square of their number. Of a key given twice the first
    // place and the last value stay, as in Python.
    static void once(Json &v) {
        const size_t n = v.keys.size();
        std::vector<size_t> order(n);
        std::iota(order.begin(), order.end(), size_t{0});
        std::ranges::stable_sort(order, [&](size_t a, size_t b) { return v.keys[a] < v.keys[b]; });
        std::vector<bool> again(n);
        for (size_t a = 0, b; a < n; a = b) {
            for (b = a + 1; b < n && v.keys[order[b]] == v.keys[order[a]]; b++) again[order[b]] = true;
            if (b > a + 1) v.items[order[a]] = std::move(v.items[order[b - 1]]);
        }
        size_t kept = 0;
        for (size_t k = 0; k < n; k++) {
            if (again[k]) continue;
            if (kept != k) v.keys[kept] = std::move(v.keys[k]), v.items[kept] = std::move(v.items[k]);
            kept++;
        }
        v.keys.resize(kept);
        v.items.resize(kept);
    }

    bool several(Json *v, const bool object) {
        constexpr size_t FEW = 16;      // up to here looking at each key is quicker than sorting them
        const bool choose = object && depth == 1 && only.size();
        do {
            std::string key;
            Json item;
            bool keep = v;
            if (object) {
                space();
                if (!string(v ? &key : nullptr) || !take(':')) return false;
                keep = keep && (!choose || std::ranges::find(only, key) != only.end());
            }
            if (!value(keep ? &item : nullptr)) return false;
            if (!keep) continue;
            if (object && v->keys.size() < FEW) {
                v->set(key, std::move(item));
                continue;
            }
            if (object) v->keys.push_back(std::move(key));
            v->items.push_back(std::move(item));
        } while (take(','));
        if (v && v->keys.size() > FEW) once(*v);
        return true;
    }

    bool value(Json *v) {
        space();
        if (i >= s.size() || (v && ++values > Json::MOST)) return false;
        const char c = s[i];
        if (c == '"') {
            if (v) v->type = Json::String;
            return string(v ? &v->text : nullptr);
        }
        if (c == '{' || c == '[') {
            if (++depth > 900) return false;
            i++;
            if (v) v->type = c == '{' ? Json::Object : Json::Array;
            const char close = c == '{' ? '}' : ']';
            if (!take(close) && !(several(v, c == '{') && take(close))) return false;
            depth--;
            return true;
        }
        const auto is = [&](Json what) { if (v) *v = std::move(what); return true; };
        if (word("true")) return is(true);
        if (word("false")) return is(false);
        if (word("null")) return true;
        const size_t start = i;
        if (!word("NaN") && !word("Infinity") && !word("-Infinity")) {
            word("-");
            if (!word("0") && !digits()) return false;
            size_t mark = i;
            if (word(".") && !digits()) i = mark;
            mark = i;
            if (word("e") || word("E")) {
                word("+") || word("-");
                if (!digits()) i = mark;
            }
        }
        if (v) v->type = Json::Number, v->text = s.substr(start, i - start);
        return true;
    }
};

// A file Python cannot decode is as good as no file. Lone surrogates are not valid UTF-8 there either.
inline bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        if (static_cast<unsigned char>(s[i]) < 0x80) { i++; continue; }
        const long p = utf8_next(s, i);
        if (p < 0 || (p >= 0xd800 && p < 0xe000)) return false;
    }
    return true;
}
}

inline std::optional<Json> Json::parse(std::string_view s, std::initializer_list<std::string_view> only) {
    if (!json_read::valid_utf8(s)) return std::nullopt;
    json_read::Reader r{s, only};
    Json v;
    if (!r.value(&v)) return std::nullopt;
    r.space();
    if (r.i != s.size()) return std::nullopt;
    return v;
}
