// Author: etonedemid
// The lines of the owner's settings files that the font and its size live in, changed as the scripts' sed and awk did.
#pragma once
#include <entropy/text.hpp>
#include <algorithm>
#include <span>
#include <vector>

namespace settings::edits {

using entropy::is_space, entropy::is_digit;

// Every line of TEXT through CHANGE, its end kept.
template <class F> std::string each_line(std::string_view text, F change) {
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        out += change(text.substr(0, end));
        if (end == std::string_view::npos) break;
        out += '\n';
        text.remove_prefix(end + 1);
    }
    return out;
}
// s/HEAD".*"/HEAD"VALUE"/g, with HEAD such as `family = `.
inline std::string quoted(std::string_view text, std::string_view head, std::string_view value) {
    const std::string opening = std::string(head) + "\"";
    return each_line(text, [&](std::string_view line) {
        const std::size_t at = line.find(opening), last = line.rfind('"');
        if (at == std::string_view::npos || last < at + opening.size()) return std::string(line);
        return std::string(line.substr(0, at)) + opening + std::string(value) + std::string(line.substr(last));
    });
}
// ^[[:space:]]*KEY[[:space:]]+
inline bool sets(std::string_view line, std::string_view key) {
    line = entropy::trim_left(line);
    return line.starts_with(key) && line.size() > key.size() && is_space(line[key.size()]);
}
// ^KEY[[:space:]]*= where MORE is "=", ^KEY = where it is " = ".
inline bool starts(std::string_view line, std::string_view key, std::string_view more, bool spaces) {
    if (!line.starts_with(key)) return false;
    line.remove_prefix(key.size());
    return (spaces ? entropy::trim_left(line) : line).starts_with(more);
}
inline std::string kitty(std::string_view text, std::string_view key, std::string_view value) {
    bool found = false;
    std::string out = each_line(text, [&](std::string_view line) {
        if (!sets(line, key)) return std::string(line);
        found = true;
        return std::string(key) + " " + std::string(value);
    });
    if (!found) ((out += "\n") += std::string(key) + " ") += std::string(value) + "\n";
    return out;
}
// The size of foot's first font: of ^font=[^,]*:size=N.
inline std::string foot_size(std::string_view text) {
    for (std::string_view line : entropy::lines(text)) {
        if (!line.starts_with("font=")) continue;
        std::string_view first = line.substr(5, line.substr(5).find(','));
        for (std::size_t at = first.rfind(":size="); at != std::string_view::npos; at = at ? first.rfind(":size=", at - 1) : std::string_view::npos) {
            std::size_t end = at + 6;
            while (end < first.size() && (is_digit(first[end]) || first[end] == '.')) ++end;
            if (end > at + 6) return std::string(first.substr(at + 6, end - at - 6));
        }
    }
    return {};
}
// s/(:size=)[0-9.]+/\1SIZE/: the first size of each line.
inline std::string sizes(std::string_view text, std::string_view size) {
    return each_line(text, [&](std::string_view line) {
        for (std::size_t at = line.find(":size="); at != std::string_view::npos; at = line.find(":size=", at + 1)) {
            std::size_t end = at + 6;
            while (end < line.size() && (is_digit(line[end]) || line[end] == '.')) ++end;
            if (end > at + 6) return std::string(line.substr(0, at + 6)) + std::string(size) + std::string(line.substr(end));
        }
        return std::string(line);
    });
}

// -- ~/.config/entropy/shell.toml: base-size under [font]
inline bool section_line(std::string_view line) { return entropy::trim_left(line).starts_with('['); }
inline bool font_section(std::string_view line) {
    line = entropy::trim_left(line);
    return line.starts_with("[font]") && (line.size() == 6 || is_space(line[6]));
}
inline bool base_line(std::string_view line) {
    line = entropy::trim_left(line);
    return line.starts_with("base-size") && entropy::trim_left(line.substr(9)).starts_with('=');
}
inline std::string base_size(std::string_view text) {
    bool in = false;
    for (std::string_view line : entropy::lines(text)) {
        if (section_line(line)) in = font_section(line);
        else if (in && base_line(line)) {
            std::string_view value = entropy::trim_left(line.substr(line.find('=') + 1));
            value = value.substr(0, value.find('#'));
            return std::string(entropy::trim(value));
        }
    }
    return {};
}
// SIZE "" takes the line away.
inline std::string with_base_size(std::string_view text, std::string_view size) {
    std::string out;
    bool in = false, done = false;
    const std::string mine = size.empty() ? std::string() : "base-size = " + std::string(size) + "\n";
    const auto all = entropy::lines(text);
    for (std::string_view line : all) {
        if (section_line(line)) {
            if (in && !done && !size.empty()) out += mine, done = true;
            in = font_section(line);
        } else if (in && base_line(line)) {
            if (!done) out += mine, done = true;
            continue;
        }
        (out += line) += '\n';
    }
    if (size.empty() || done) return out;
    if (!in) {
        if (!all.empty()) out += '\n';
        out += "[font]\n";
    }
    return out += mine;
}

// -- ~/.config/fontconfig/fonts.conf
inline std::string xml(std::string_view value) {
    std::string out;
    for (char c : value) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&apos;";
        else out += c;
    }
    return out;
}
// TEXT with its comments blank and every other letter at its place.
inline std::string without_comments(std::string_view text) {
    std::string out(text);
    for (std::size_t at = 0; (at = text.find("<!--", at)) != std::string_view::npos;) {
        std::size_t end = text.find("-->", at + 4);
        end = end == std::string_view::npos ? text.size() : end + 3;
        std::ranges::fill(std::span(out).subspan(at, end - at), ' ');
        at = end;
    }
    return out;
}
// What NAME is set to in TAG, "<edit name='family'>", or OTHERWISE.
inline std::string attribute(std::string_view tag, std::string_view name, std::string_view otherwise) {
    for (std::size_t at = 0; (at = tag.find(name, at + 1)) != std::string_view::npos;) {
        if (!is_space(tag[at - 1])) continue;
        std::string_view rest = entropy::trim_left(tag.substr(at + name.size()));
        if (!rest.starts_with('=')) continue;
        rest = entropy::trim_left(rest.substr(1));
        if (rest.empty() || (rest.front() != '"' && rest.front() != '\'')) continue;
        const std::size_t end = rest.find(rest.front(), 1);
        if (end != std::string_view::npos) return std::string(rest.substr(1, end - 1));
    }
    return std::string(otherwise);
}
// Behind the ">" of the tag that TEXT begins with, or npos.
inline std::size_t tag_end(std::string_view text) {
    char quote = 0;
    for (std::size_t at = 1; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '<') break;
        if (quote) quote = c == quote ? '\0' : quote;
        else if (c == '"' || c == '\'') quote = c;
        else if (c == '>') return at + 1;
    }
    return std::string_view::npos;
}
// Is it XML that fontconfig reads: one <fontconfig>, and every tag in it closed? Without its comments.
inline bool well_formed(std::string_view text) {
    std::vector<std::string_view> open;
    bool root = false;
    for (std::size_t at = 0; (at = text.find('<', at)) != std::string_view::npos;) {
        const std::string_view rest = text.substr(at);
        std::size_t size = rest.starts_with("<?") ? rest.find("?>") : rest.starts_with("<![CDATA[") ? rest.find("]]>") : tag_end(rest);
        if (size == std::string_view::npos) return false;
        if (rest.starts_with("</")) {
            std::string_view name = rest.substr(2, size - 3);
            while (!name.empty() && is_space(name.back())) name.remove_suffix(1);
            if (open.empty() || name != open.back()) return false;
            open.pop_back();
        } else if (!rest.starts_with("<?") && !rest.starts_with("<!")) {
            std::size_t end = 1;
            while (end < size - 1 && !is_space(rest[end]) && rest[end] != '/') ++end;
            const std::string_view name = rest.substr(1, end - 1);
            if (name.empty() || (open.empty() && (root || name != "fontconfig"))) return false;
            root = true;
            if (rest[size - 2] != '/') open.push_back(name);
        }
        at += size;
    }
    return root && open.empty();
}
// The parts <NAME ...>...</NAME> of a text, from their "<" on and without their last tag, and where they begin.
struct Element {
    std::size_t at;
    std::string_view text;
    std::size_t body_at() const { return std::min(text.size(), tag_end(text)); }
    std::string_view tag() const { return text.substr(0, body_at()); }
    std::string_view body() const { return text.substr(body_at()); }
    std::string set(std::string_view name, std::string_view otherwise = {}) const { return attribute(tag(), name, otherwise); }
};
inline std::vector<Element> elements(std::string_view text, std::string_view name) {
    const std::string opening = "<" + std::string(name), closing = "</" + std::string(name);
    std::vector<Element> out;
    for (std::size_t at = 0; (at = text.find(opening, at)) != std::string_view::npos;) {
        const std::size_t behind = at + opening.size();
        if (behind == text.size() || (text[behind] != '>' && !is_space(text[behind]))) { at = behind; continue; }
        std::size_t end = text.find(closing, behind);
        while (end != std::string_view::npos && end + closing.size() < text.size() && text[end + closing.size()] != '>' && !is_space(text[end + closing.size()])) end = text.find(closing, end + 1);
        if (end == std::string_view::npos) break;
        out.push_back({at, text.substr(at, end - at)});
        at = end;
    }
    return out;
}
// The family of monospace set in OLD, whose other rules stay. The script wrote the whole file over them, as is done here where
// fontconfig could not read it.
inline std::string fontconfig(std::string_view old, std::string_view family) {
    const std::string name = xml(family), clean = without_comments(old);
    const bool good = well_formed(clean);
    const std::string mine = "  <match target=\"pattern\">\n    <test name=\"family\" qual=\"any\">\n      <string>monospace</string>\n    </test>\n"
                             "    <edit name=\"family\" mode=\"prepend_first\" binding=\"strong\">\n      <string>" + name + "</string>\n    </edit>\n  </match>\n";
    // Of all rules for monospace the last one wins. It is changed where it is like ours; a new one goes behind any other.
    const std::vector<Element> rules = good ? elements(clean, "match") : std::vector<Element>();
    for (std::size_t i = rules.size(); i-- > 0;) {
        const Element &rule = rules[i];
        if (rule.set("target", "pattern") != "pattern") continue;
        const auto asks = elements(rule.text, "test"), sets = elements(rule.text, "edit");
        const bool ours = asks.size() == 1 && asks[0].set("name") == "family" && asks[0].set("qual", "any") == "any" && asks[0].set("compare", "eq") == "eq"
                          && entropy::trim(asks[0].body()) == "<string>monospace</string>";
        if (!ours && !asks.empty() && !rule.text.contains("monospace")) continue;       // about another font
        if (!ours || sets.size() != 1 || sets[0].set("name") != "family" || sets[0].set("mode") != "prepend_first" || sets[0].set("binding") != "strong") break;
        const auto families = elements(sets[0].text, "string");
        if (families.empty()) break;
        const std::size_t open = rule.at + sets[0].at + families[0].at + families[0].body_at();
        return std::string(old.substr(0, open)) + name + std::string(old.substr(open + families[0].body().size()));
    }
    if (const std::size_t end = clean.rfind("</fontconfig"); good && end != std::string::npos) return std::string(old.substr(0, end)) + mine + std::string(old.substr(end));
    return "<?xml version=\"1.0\"?>\n<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n<fontconfig>\n" + mine + "</fontconfig>\n";
}

}
