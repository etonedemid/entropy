// Author: etonedemid
// The part of TOML that a kit is written in: NAME = "text", """text""", 'text' or a list of those. Nothing for all else, which
// tomllib in Python reads, or says what is wrong with.
#pragma once
#include <entropy/json.hpp>
#include "letters.hpp"
#include <map>

namespace command {

struct Value {
    bool list = false;
    std::vector<std::string> texts;     // one when it is no list
};
using Table = std::map<std::string, Value, std::less<>>;

class TomlReader {
    std::string_view rest;

    bool take(std::string_view what) {
        if (!rest.starts_with(what)) return false;
        rest.remove_prefix(what.size());
        return true;
    }
    void spaces() { while (take(" ") || take("\t")) {} }
    bool comment() {
        if (rest.starts_with('#')) rest.remove_prefix(std::min(rest.find('\n'), rest.size()));
        return true;
    }
    void blank() { while (comment() && (take(" ") || take("\t") || take("\n"))) {} }

    bool escape(std::string &out, bool several) {
        constexpr std::string_view from = "btnfr\"\\", to = "\b\t\n\f\r\"\\";
        if (rest.empty()) return false;
        const char c = rest.front();
        rest.remove_prefix(1);
        if (const auto at = from.find(c); at != from.npos) { out += to[at]; return true; }
        if (c == 'u' || c == 'U') {
            const std::size_t digits = c == 'u' ? 4 : 8;
            auto code = rest.size() < digits ? std::nullopt : number<std::uint32_t>(rest.substr(0, digits), 16);
            if (!code || *code > 0x10ffff || (*code >= 0xd800 && *code < 0xe000)) return false;
            rest.remove_prefix(digits);
            utf8_put(out, static_cast<long>(*code));
            return true;
        }
        // A backslash at the end of a line takes the line's end and the space of the next with it.
        const std::size_t next = several && c == '\n' ? rest.find_first_not_of(" \t\n") : rest.npos;
        rest.remove_prefix(next == rest.npos ? 0 : next);
        return next != rest.npos;
    }
    bool text(std::string &out) {
        const bool several = take("\"\"\"");
        if (several) take("\n");
        else if (take("'")) {
            const std::size_t end = rest.find('\'');
            if (end == rest.npos || rest.substr(0, end).contains('\n') || (!end && rest.substr(1).starts_with('\''))) return false;
            out = rest.substr(0, end);
            rest.remove_prefix(end + 1);
            return true;
        } else if (!take("\"")) return false;
        const std::string_view end = several ? "\"\"\"" : "\"";
        while (!rest.empty()) {
            if (take(end)) return !several || !rest.starts_with('"');       // """" ends with a quote of the text itself
            const char c = rest.front();
            rest.remove_prefix(1);
            if (c == '\\') { if (!escape(out, several)) return false; }
            else if (c == '\n' && !several) return false;
            else out += c;
        }
        return false;
    }
    bool value(Value &out) {
        if (!take("[")) return text(out.texts.emplace_back());
        out.list = true;
        for (blank(); !take("]"); blank()) {
            if (!text(out.texts.emplace_back())) return false;
            blank();
            if (!take(",") && !rest.starts_with(']')) return false;
        }
        return true;
    }
public:
    static std::optional<Table> read(std::string_view text) {
        for (std::string_view left = text; !left.empty();)
            if (const long c = next_letter(left).code; c < 0 || (c < 0x20 && c != '\n' && c != '\t') || c == 0x7f) return std::nullopt;
        TomlReader r;
        r.rest = text;
        Table out;
        for (r.blank(); !r.rest.empty(); r.blank()) {
            std::size_t n = 0;
            while (n < r.rest.size() && (is_word(r.rest[n]) || r.rest[n] == '-')) ++n;
            const std::string name(r.rest.substr(0, n));
            r.rest.remove_prefix(n);
            r.spaces();
            if (!n || out.contains(name) || !r.take("=")) return std::nullopt;
            r.spaces();
            if (!r.value(out[name])) return std::nullopt;
            r.spaces();
            r.comment();
            if (!r.rest.empty() && !r.take("\n")) return std::nullopt;
        }
        return out;
    }
};

// A package's name as a kit may give it: never an option or a path.
constexpr bool is_package(std::string_view name) {
    if (name.empty() || !(is_word(name.front()) || name.front() == '@')) return false;
    for (char c : name) if (!is_word(c) && !std::string_view("@.+:-").contains(c)) return false;
    return true;
}

// The names a package stands in for, from its file "desc": what comes before =, < and >.
template <class F> void each_provided(std::string_view desc, F &&with) {
    constexpr std::string_view head = "\n%PROVIDES%\n";
    const bool first = desc.starts_with(head.substr(1));
    const std::size_t at = first ? 0 : desc.find(head);
    if (at == desc.npos) return;
    for (std::string_view rest = desc.substr(at + head.size() - first); !rest.empty();) {
        const std::string_view line = rest.substr(0, rest.find('\n'));
        if (line.empty()) return;
        with(line.substr(0, line.find_first_of("=<>")));
        rest.remove_prefix(std::min(rest.size(), line.size() + 1));
    }
}

}
