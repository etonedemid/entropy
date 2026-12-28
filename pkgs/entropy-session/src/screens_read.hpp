// Author: etonedemid
// What Hyprland says of the screens, and what ~/.config/hypr/monitors.lua says of one of them, read as entropy-hyprland-monitor-clamshell
// reads it: line by line, and only plain values count.
#pragma once
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <algorithm>
#include <cmath>

namespace entropy::session {

struct Screen {
    std::string name, description, scale;       // the scale as it is written there, "null" when it has none
    std::optional<bool> disabled;
    bool modeless = false;                      // no width or no height
    [[nodiscard]] bool on() const { return disabled == false; }
    [[nodiscard]] bool off() const { return disabled == true; }
    [[nodiscard]] bool inner() const { return name.starts_with("eDP-") || name.starts_with("LVDS-") || name.starts_with("DSI-"); }
};

// Nothing when it is no list of screens: then nothing may be concluded.
inline std::optional<std::vector<Screen>> read_screens(std::string_view answer) {
    auto all = Json::parse(answer);
    if (!all || all->type != Json::Array) return std::nullopt;
    std::vector<Screen> out;
    for (const Json &one : all->items) {
        const Json &name = one["name"], &off = one["disabled"], &width = one["width"], &height = one["height"];
        if (!one.is_object() || !name.is_string()) return std::nullopt;
        Screen s;
        s.name = name.text;
        s.description = one["description"].text;
        s.scale = one["scale"].str();
        if (off.type == Json::Bool) s.disabled = off.flag;
        s.modeless = (width.type == Json::Number && width.num() == 0) || (height.type == Json::Number && height.num() == 0);
        out.push_back(std::move(s));
    }
    return out;
}
inline const Screen *inner_screen(const std::vector<Screen> &all) {
    auto found = std::ranges::find_if(all, &Screen::inner);
    return found == all.end() ? nullptr : std::to_address(found);
}
// Hyprland's FALLBACK stands in when nothing is left; it is no screen.
inline bool outer_on(const std::vector<Screen> &all) {
    return std::ranges::any_of(all, [](const Screen &s) { return !s.inner() && s.name != "FALLBACK" && s.on(); });
}

// Only a name like this goes into Lua.
inline bool plain_name(std::string_view name) {
    return !name.empty() && std::ranges::all_of(name, [](char c) { return is_word(c) || c == '.' || c == '-'; });
}
// 2 or 1.25
inline bool is_scale(std::string_view text) {
    std::size_t dot = text.find('.');
    auto digits = [](std::string_view t) { return !t.empty() && std::ranges::all_of(t, is_digit); };
    return digits(text.substr(0, dot)) && (dot == std::string_view::npos || digits(text.substr(dot + 1)));
}
inline bool same_scale(std::string_view a, std::string_view b) {
    if (!is_scale(a) || !is_scale(b)) return false;
    return std::fabs(number<double>(a).value_or(0) - number<double>(b).value_or(1)) < 0.001;
}
inline bool is_position(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](char c) { return is_word(c) || c == '-' || c == '.' || c == '+'; });
}
// 1920x1080 or 1920x1080@59.94
inline bool is_mode(std::string_view text) {
    std::size_t cross = text.find('x'), at = text.find('@');
    if (cross == std::string_view::npos) return false;
    auto digits = [](std::string_view t) { return !t.empty() && std::ranges::all_of(t, is_digit); };
    std::string_view height = text.substr(cross + 1, at == std::string_view::npos ? at : at - cross - 1);
    if (at != std::string_view::npos && (at < cross || at + 1 == text.size() || !std::ranges::all_of(text.substr(at + 1), [](char c) { return is_digit(c) || c == '.'; }))) return false;
    return digits(text.substr(0, cross)) && digits(height);
}

class MonitorsLua {
    std::string text;
    std::vector<std::string> rules;     // without what is a comment there, also one over several lines

    static std::string_view after_spaces(std::string_view s) { return trim_left(s); }
    // Behind WORD and the spaces around it, or nothing.
    static bool pass(std::string_view &s, std::string_view word) {
        s = after_spaces(s);
        if (!s.starts_with(word)) return false;
        s.remove_prefix(word.size());
        return true;
    }
    static bool is_rule(std::string_view line, std::string_view output) {
        if (!pass(line, "hl.monitor({")) return false;
        std::string want = '"' + std::string(output) + '"';
        for (std::size_t at = 0; (at = line.find("output", at)) != std::string_view::npos; ++at)
            if (std::string_view rest = line.substr(at + 6); pass(rest, "=") && after_spaces(rest).starts_with(want)) return true;
        return false;
    }
    // KEY's value, when it is all there is between the = and the next , ; } or the end. The last one of the line counts.
    static std::optional<std::string_view> value_in(std::string_view line, std::string_view key) {
        for (std::size_t at = line.rfind(key); at != std::string_view::npos && at > 0; at = line.rfind(key, at - 1)) {
            std::string_view rest = line.substr(at + key.size());
            if (char before = line[at - 1]; (before != '{' && before != ',' && before != ';' && !is_space(before)) || !pass(rest, "=")) continue;
            rest = after_spaces(rest);
            auto ends = [](std::string_view behind) { behind = trim_left(behind); return behind.empty() || behind.front() == ',' || behind.front() == ';' || behind.front() == '}'; };
            if (std::size_t quote = rest.starts_with('"') ? rest.find('"', 1) : std::string_view::npos; quote != std::string_view::npos && ends(rest.substr(quote + 1))) return rest.substr(0, quote + 1);
            std::size_t end = 0;
            while (end < rest.size() && rest[end] != ',' && rest[end] != ';' && rest[end] != '}' && !is_space(rest[end])) ++end;
            if (end && ends(rest.substr(end))) return rest.substr(0, end);
        }
        return std::nullopt;
    }
    static bool in_quotes(std::string_view v) { return v.size() >= 2 && v.front() == '"' && v.back() == '"'; }
    static std::string without(std::string_view v) { return std::string(in_quotes(v) ? v.substr(1, v.size() - 2) : v); }

public:
    explicit MonitorsLua(std::string from) : text(std::move(from)) {
        bool inside = false;
        for (std::string_view line : lines(text)) {
            std::string kept;
            while (!line.empty()) {
                if (inside) {
                    std::size_t end = line.find("]]");
                    if (end == std::string_view::npos) break;
                    line.remove_prefix(end + 2);
                    inside = false;
                    continue;
                }
                std::size_t begin = line.find("--");
                kept += line.substr(0, begin);
                if (begin == std::string_view::npos) break;
                line.remove_prefix(begin + 2);
                if (!line.starts_with("[[")) break;
                line.remove_prefix(2);
                inside = true;
            }
            rules.push_back(std::move(kept));
        }
    }
    // `entropy_monitor_panel_settings = false`: the file alone decides, not the panel.
    [[nodiscard]] bool alone() const {
        return std::ranges::any_of(rules, [](std::string_view line) { return pass(line, "entropy_monitor_panel_settings") && pass(line, "=") && pass(line, "false"); });
    }
    // What `local NAME = ...` gives it, where that is one value and no sum.
    [[nodiscard]] std::string local(std::string_view name) const {
        if (name.empty() || is_digit(name.front()) || !std::ranges::all_of(name, is_word)) return {};
        for (std::string_view line : lines(text)) {
            if (!pass(line, "local") || line.empty() || !is_space(line.front()) || !pass(line, name) || !pass(line, "=")) continue;
            line = after_spaces(line);
            std::size_t end = 0;
            if (line.starts_with('"')) end = line.find('"', 1) == std::string_view::npos ? 0 : line.find('"', 1) + 1;
            else while (end < line.size() && line[end] != '"' && !is_space(line[end])) ++end;
            std::string_view rest = after_spaces(line.substr(end));
            if (end && (rest.empty() || rest.starts_with("--"))) return without(line.substr(0, end));
        }
        return {};
    }
    // KEY in the rule for OUTPUT; a bare word may be the name of a local.
    [[nodiscard]] std::string value(std::string_view output, std::string_view key) const {
        for (std::string_view line : rules) {
            if (!is_rule(line, output)) continue;
            auto found = value_in(line, key);
            if (!found) continue;
            if (in_quotes(*found)) return without(*found);
            std::string named = local(*found);
            return named.empty() ? std::string(*found) : named;
        }
        return {};
    }
};

// Field N, from 1, of a line with tabs between them. "" where there is none.
inline std::string field(std::string_view line, std::size_t n) {
    for (; n > 1; --n) {
        std::size_t tab = line.find('\t');
        if (tab == std::string_view::npos) return {};
        line.remove_prefix(tab + 1);
    }
    return std::string(line.substr(0, line.find('\t')));
}

}
