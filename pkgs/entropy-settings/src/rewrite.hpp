// Author: etonedemid
// A JSON file changed in place: what was not asked for keeps its very bytes, spacing and order included. shell.json is its
// owner's own file.
#pragma once
#include <entropy/error.hpp>
#include <entropy/json.hpp>
#include <algorithm>
#include <numeric>

namespace settings::json {

inline constexpr int depth_limit = 64;
inline constexpr std::size_t size_limit = 1U << 20U;

struct Node;
struct Part {
    std::size_t lead = 0, key_at = 0, end = 0;     // the space before it starts at LEAD, the key at KEY_AT, END is at the , ] or }
    std::string key;
    std::vector<Node> value;                       // one
};
struct Node {
    std::size_t begin = 0, end = 0;
    char kind = 'v';                               // { [ or v
    std::vector<Part> parts;
};

// Where each value of TEXT is. TEXT was found to be JSON: here only its bounds are looked at.
class Scanner {
    std::string_view text;
    std::size_t at = 0;
    void space() { while (at < text.size() && (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t')) ++at; }
    bool is(char c) const { return at < text.size() && text[at] == c; }
    bool string() {
        if (!is('"')) return false;
        for (++at; at < text.size(); ++at) {
            if (text[at] == '\\') ++at;
            else if (text[at] == '"') { ++at; return true; }
        }
        return false;
    }
public:
    explicit Scanner(std::string_view from) : text(from) {}
    bool value(Node &out, int depth) {
        space();
        out.begin = at;
        if (is('{') || is('[')) {
            if (depth >= depth_limit) return false;
            out.kind = text[at++];
            const char close = out.kind == '{' ? '}' : ']';
            std::size_t lead = at;
            space();
            while (!is(close)) {
                Part part;
                part.lead = lead;
                part.key_at = at;
                if (out.kind == '{') {
                    if (!string()) return false;
                    auto key = Json::parse(text.substr(part.key_at, at - part.key_at));
                    if (!key) return false;
                    part.key = std::move(key->text);
                    space();
                    if (!is(':')) return false;
                    ++at;
                }
                part.value.emplace_back();
                if (!value(part.value.front(), depth + 1)) return false;
                space();
                part.end = at;
                out.parts.push_back(std::move(part));
                if (!is(',')) break;
                lead = ++at;
                space();
            }
            if (!is(close)) return false;
            ++at;
        } else if (is('"')) {
            if (!string()) return false;
        } else {
            // NaN and Infinity are no JSON: the shell would not read the file.
            while (at < text.size() && std::string_view(",]} \n\r\t").find(text[at]) == std::string_view::npos) ++at;
            std::string_view word = text.substr(out.begin, at - out.begin);
            if (word.empty() || word.find_first_of("NI") != std::string_view::npos) return false;
        }
        out.end = at;
        return true;
    }
    bool whole(Node &out) {
        if (!value(out, 0)) return false;
        space();
        return at == text.size();
    }
};

// JSON as the shell reads it: Json::parse() takes NaN too.
inline bool strict(std::string_view text) {
    Node node;
    return Scanner(text).whole(node);
}
inline std::string plain(const Json &v) { return v.dump(false, true); }

// The values of an object by key, also where there are very many.
class Finder {
    const Json &from;
    std::vector<std::size_t> order;
public:
    explicit Finder(const Json &object) : from(object) {
        if (from.keys.size() <= 16) return;
        order.resize(from.keys.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::ranges::sort(order, {}, [&](std::size_t i) -> const std::string & { return from.keys[i]; });
    }
    const Json *operator()(const std::string &key) const {
        if (order.empty()) return from.find(key);
        auto found = std::ranges::lower_bound(order, key, {}, [&](std::size_t i) -> const std::string & { return from.keys[i]; });
        return found != order.end() && from.keys[*found] == key ? &from.items[*found] : nullptr;
    }
};

// VALUE as new text. INDENT is that of the line it begins on, LINE what ends one; ONE_LINE as in { "id": "x" }.
inline std::string pretty(const Json &v, const std::string &indent, const std::string &unit, bool one_line, std::string_view line = "\n") {
    if (v.type != Json::Object && v.type != Json::Array) return plain(v);
    const bool object = v.type == Json::Object;
    std::string out(1, object ? '{' : '[');
    const std::string inner = indent + unit;
    for (std::size_t i = 0; i < v.items.size(); ++i) {
        if (i) out += ',';
        if (!one_line) (out += line) += inner;
        else if (i || object) out += ' ';
        if (object) Json::quote(out, v.keys[i], false), out += ": ";
        out += pretty(v.items[i], one_line ? indent : inner, unit, one_line, line);
    }
    if (!v.items.empty() && !one_line) (out += line) += indent;
    else if (!v.items.empty() && object) out += ' ';
    return out += object ? '}' : ']';
}

class Writer {
    std::string_view text;
    std::string unit = "  ", line = "\n";      // a step to the right, and what ends a line
    std::vector<std::size_t> starts{0};     // of the lines

    std::string_view of(const Node &n) const { return text.substr(n.begin, n.end - n.begin); }
    bool one_line(const Node &n, bool parent) const { return n.parts.empty() ? parent : of(n).find('\n') == std::string_view::npos; }
    std::string indent_at(std::size_t at) const {
        const std::size_t start = *std::prev(std::ranges::upper_bound(starts, at));
        std::size_t end = start;
        while (end < text.size() && (text[end] == ' ' || text[end] == '\t')) ++end;
        return std::string(text.substr(start, end - start));
    }
    // The last occurrence of a key is the one that counts.
    static std::vector<bool> counting(const Node &n) {
        std::vector<std::size_t> order(n.parts.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::ranges::stable_sort(order, {}, [&](std::size_t i) -> const std::string & { return n.parts[i].key; });
        std::vector<bool> counts(order.size(), true);
        for (std::size_t i = 1; i < order.size(); ++i)
            if (n.parts[order[i]].key == n.parts[order[i - 1]].key) counts[order[i - 1]] = false;
        return counts;
    }
public:
    explicit Writer(std::string_view from) : text(from) {
        bool known = false;
        if (const std::size_t end = from.find('\n'); end != std::string_view::npos && end && from[end - 1] == '\r') line = "\r\n";
        for (std::size_t at = from.find('\n'); at != std::string_view::npos; at = from.find('\n', at + 1)) {
            starts.push_back(at + 1);
            if (known) continue;
            std::size_t end = at + 1;
            while (end < from.size() && (from[end] == ' ' || from[end] == '\t')) ++end;
            if (end > at + 1 && end - at - 1 <= 8) unit = from.substr(at + 1, end - at - 1), known = true;
        }
    }
    bool same(const Node &n, const Json &v) const {
        if (n.kind == 'v') {
            auto had = Json::parse(of(n));
            return had && had->type == v.type && (v.type == Json::Number ? had->text == v.text : *had == v);
        }
        if (v.type != (n.kind == '{' ? Json::Object : Json::Array)) return false;
        if (n.kind == '[') {
            if (n.parts.size() != v.items.size()) return false;
            for (std::size_t i = 0; i < n.parts.size(); ++i)
                if (!same(n.parts[i].value.front(), v.items[i])) return false;
            return true;
        }
        const std::vector<bool> counts = counting(n);
        if (static_cast<std::size_t>(std::ranges::count(counts, true)) != v.keys.size()) return false;
        const Finder find(v);
        for (std::size_t i = 0; i < n.parts.size(); ++i) {
            if (!counts[i]) continue;
            const Json *now = find(n.parts[i].key);
            if (!now || !same(n.parts[i].value.front(), *now)) return false;
        }
        return true;
    }
    std::string emit(const Node &n, const Json &v, bool parent_one_line) const {
        if (same(n, v)) return std::string(of(n));
        const bool object = v.type == Json::Object;
        if (!object && v.type != Json::Array) return plain(v);
        if (n.kind != (object ? '{' : '['))
            return pretty(v, indent_at(n.begin), unit, n.kind != 'v' && one_line(n, parent_one_line), line);
        const bool flat = one_line(n, parent_one_line);
        const std::string indent = indent_at(n.begin);
        // The space before the first one and between two, and before the closing bracket, as this very container has them.
        auto lead_of = [&](std::size_t i) { return std::string(text.substr(n.parts[i].lead, n.parts[i].key_at - n.parts[i].lead)); };
        const std::string first = !n.parts.empty() ? lead_of(0) : flat ? (object ? " " : "") : line + indent + unit;
        const std::string between = n.parts.size() > 1 ? lead_of(1) : flat || (!n.parts.empty() && first.find('\n') == std::string::npos) ? " " : first;
        std::string closing = flat ? (object ? " " : "") : line + indent;
        if (!n.parts.empty()) {
            const std::size_t from = n.parts.back().value.front().end;
            closing = text.substr(from, n.parts.back().end - from);
        }
        const std::string inner = between.find('\n') == std::string::npos ? indent : between.substr(between.rfind('\n') + 1);
        // A new value looks like its neighbors: { "id": "x" } where they are written that way.
        auto fresh = [&](const Json &value) {
            bool like = flat;
            for (const auto &part : n.parts) {
                const Node &child = part.value.front();
                if (!child.parts.empty() && child.kind == (value.type == Json::Object ? '{' : '[')) like = one_line(child, flat);
            }
            return pretty(value, inner, unit, like, line);
        };
        std::vector<std::pair<const Part *, std::string>> out;     // where it stood, and its text from the key on
        auto kept = [&](const Part &part, const Json &value) {
            const Node &child = part.value.front();
            out.emplace_back(&part, std::string(text.substr(part.key_at, child.begin - part.key_at)) + emit(child, value, flat));
        };
        if (object) {
            std::vector<bool> done(v.keys.size());
            const std::vector<bool> counts = counting(n);
            const Finder find(v);
            for (std::size_t i = 0; i < n.parts.size(); ++i) {
                const Part &part = n.parts[i];
                const Json *now = find(part.key);
                if (!now) continue;
                done[static_cast<std::size_t>(now - v.items.data())] = true;
                if (counts[i]) kept(part, *now);
                else out.emplace_back(&part, std::string(text.substr(part.key_at, part.value.front().end - part.key_at)));
            }
            for (std::size_t i = 0; i < v.keys.size(); ++i) {
                if (done[i]) continue;
                std::string body;
                Json::quote(body, v.keys[i], false);
                out.emplace_back(nullptr, body + ": " + fresh(v.items[i]));
            }
        } else {
            // An item that stays keeps its text, wherever it goes; one that changed is written over the one it stood for.
            std::vector<const Part *> from(v.items.size(), nullptr);
            std::vector<bool> used(n.parts.size());
            const bool few = n.parts.size() * v.items.size() <= 250000;
            // Of very many only those before and behind the change are looked for.
            const std::size_t both = few ? 0 : std::min(n.parts.size(), v.items.size());
            std::size_t before = 0, behind = 0;
            for (; before < both && same(n.parts[before].value.front(), v.items[before]); ++before) used[before] = true, from[before] = &n.parts[before];
            for (; behind < both - before; ++behind) {
                const std::size_t part = n.parts.size() - 1 - behind, item = v.items.size() - 1 - behind;
                if (!same(n.parts[part].value.front(), v.items[item])) break;
                used[part] = true, from[item] = &n.parts[part];
            }
            for (std::size_t i = 0; few && i < v.items.size(); ++i)
                for (std::size_t k = 0; k < n.parts.size(); ++k) {
                    const std::size_t j = (i + k) % n.parts.size();     // the one at its own place first
                    if (!used[j] && same(n.parts[j].value.front(), v.items[i])) { used[j] = true; from[i] = &n.parts[j]; break; }
                }
            for (std::size_t i = 0; i < v.items.size(); ++i) {
                if (!from[i] && i < n.parts.size() && !used[i]) { used[i] = true; from[i] = &n.parts[i]; }
                if (from[i]) kept(*from[i], v.items[i]);
                else out.emplace_back(nullptr, fresh(v.items[i]));
            }
        }
        std::string joined(1, object ? '{' : '[');
        for (std::size_t i = 0; i < out.size(); ++i) {
            const Part *had = out[i].first;
            const std::size_t was = had ? static_cast<std::size_t>(had - n.parts.data()) : 0;
            if (i) joined += ',';
            joined += i == 0 ? first : had && was ? lead_of(was) : between;
            joined += out[i].second;
            // Space before a comma stays too.
            if (had && i + 1 < out.size() && was + 1 < n.parts.size()) joined += text.substr(had->value.front().end, had->end - had->value.front().end);
        }
        if (!out.empty()) joined += closing;
        return joined += object ? '}' : ']';
    }
};

// TEXT as a value, when it is a JSON object that the shell can read.
inline entropy::Result<Json> read(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    if (text.size() > size_limit) return entropy::fail("is larger than it may be");
    auto value = Json::parse(text);
    Node node;
    if (!value || !Scanner(text).whole(node)) return entropy::fail("has a mistake in it");
    if (!value->is_object()) return entropy::fail("is not a set of names and values");
    return std::move(*value);
}

// TEXT, which read() took, so changed that it says WANTED.
inline std::string rewrite(std::string_view text, const Json &wanted) {
    const bool mark = text.starts_with("\xEF\xBB\xBF");
    std::string_view body = text.substr(mark ? 3 : 0);
    Node node;
    if (Scanner(body).whole(node)) {
        const std::string changed = Writer(body).emit(node, wanted, false);
        std::string out = std::string(text.substr(0, (mark ? 3 : 0) + node.begin)) + changed + std::string(body.substr(node.end));
        if (auto again = read(out); again && *again == wanted) return out;
    }
    return pretty(wanted, "", "  ", false) + "\n";     // never a file that says something else
}

}
