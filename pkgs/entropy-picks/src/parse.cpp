#include "parse.hpp"
#include <algorithm>
#include <map>
#include <set>

using entropy::lines;

namespace picks {
namespace {

void put(const Json &v, std::string &out, std::size_t depth, bool sorted) {
    if ((v.type != Json::Array && v.type != Json::Object) || v.items.empty()) {
        std::string one = v.dump(false, true);
        entropy::replace_all(one, "\x7f", "\\u007f");
        out += one;
        return;
    }
    const bool object = v.type == Json::Object;
    std::vector<std::size_t> order(v.items.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    if (object && sorted) std::ranges::sort(order, {}, [&](std::size_t i) -> const std::string & { return v.keys[i]; });
    out += object ? '{' : '[';
    for (std::size_t i = 0; i < order.size(); ++i) {
        out += i ? ",\n" : "\n";
        out.append((depth + 1) * 2, ' ');
        if (object) {
            std::string key;
            Json::quote(key, v.keys[order[i]], false);
            entropy::replace_all(key, "\x7f", "\\u007f");
            (out += key) += ": ";
        }
        put(v.items[order[i]], out, depth + 1, sorted);
        if (out.size() > 32U << 20U) return;        // nobody's manifest: the depth of it makes the indent grow
    }
    out += '\n';
    out.append(depth * 2, ' ');
    out += object ? '}' : ']';
}

// jq's `//`: null and false are as good as not there.
const Json *real(const Json &object, std::string_view key) {
    const Json *v = object.find(key);
    return v && v->type != Json::Null && !(v->type == Json::Bool && !v->flag) ? v : nullptr;
}
bool yes(const Json &object, std::string_view key) { return real(object, key) != nullptr; }

// @tsv
std::string cell(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}
// awk's %-Ns, which counts letters.
std::string column(std::string_view text, std::size_t width) {
    std::size_t letters = 0;
    for (char c : text) letters += (static_cast<unsigned char>(c) & 0xc0U) != 0x80U;
    std::string out(text);
    if (letters < width) out.append(width - letters, ' ');
    return out;
}
std::string word(const Json &v) { return v.type == Json::Null ? std::string() : v.str(); }

}

std::string pretty(const Json &value, bool sorted) {
    std::string out;
    put(value, out, 0, sorted);
    return out;
}

std::optional<Json> catalog_entry(const Json &manifest, const std::string &path) {
    if (manifest.type != Json::Object && manifest.type != Json::Null) return std::nullopt;
    auto or_else = [&](std::string_view key, Json otherwise) { const Json *v = real(manifest, key); return v ? *v : std::move(otherwise); };
    const Json id = or_else("id", Json(""));
    if (!id.is_string()) return std::nullopt;

    std::string folder = path;
    if (folder.ends_with("/manifest.json")) folder.resize(folder.size() - std::string_view("/manifest.json").size());
    else if (folder.ends_with(".manifest.json")) {
        const std::size_t slash = folder.rfind('/');
        if (slash != std::string::npos && folder.size() - slash - 1 > std::string_view(".manifest.json").size()) folder.resize(slash);
    }
    Json out = Json::object();
    out.set("id", id);
    const Json *name = real(manifest, "name");
    out.set("name", name ? *name : id);
    out.set("description", or_else("description", Json("")));
    out.set("kinds", or_else("kinds", Json::array()));
    out.set("firstParty", Json(id.text.starts_with("entropy.")));
    out.set("manifestPath", Json(path));
    out.set("sourceDir", Json(folder));
    const Json entries = or_else("entryPoints", Json::object());
    out.set("entryPoints", entries);
    out.set("barWidget", or_else("barWidget", Json()));
    out.set("bar", or_else("bar", Json()));
    if (!entries.is_object()) return std::nullopt;
    for (auto [key, into] : {std::pair{"barWidget", "barWidgetPath"}, std::pair{"bar", "barPath"}}) {
        const Json &at = entries[key];
        if (at.type == Json::Null) out.set(into, Json());
        else if (at.is_string()) out.set(into, Json(folder + "/" + at.text));
        else return std::nullopt;
    }
    return out;
}

std::optional<std::string> plugin_table(const Json &plugins) {
    if (plugins.type != Json::Array && plugins.type != Json::Object) return std::nullopt;
    auto row = [](const std::array<std::string, 5> &c) { return column(c[0], 32) + " " + column(c[1], 9) + " " + column(c[2], 11) + " " + column(c[3], 18) + " " + c[4] + "\n"; };
    std::string out = row({"ID", "STATE", "SOURCE", "KINDS", "NAME"});
    for (const Json &p : plugins.items) {
        if (!p.is_object() && p.type != Json::Null) return std::nullopt;
        std::string kinds;
        if (const Json *k = real(p, "kinds")) {
            if (k->type != Json::Array && k->type != Json::Object) return std::nullopt;
            for (std::size_t i = 0; i < k->items.size(); ++i) {
                if (i) kinds += ',';
                kinds += word(k->items[i]);
            }
        }
        const Json *name = real(p, "name");
        out += row({cell(word(p["id"])), yes(p, "enabled") ? "enabled" : "disabled", yes(p, "firstParty") ? "first-party" : "third-party", cell(kinds), cell(name ? name->str() : std::string())});
    }
    return out;
}

std::optional<std::string> plugin_rows(const Json &plugins, std::string_view verb) {
    if (plugins.type != Json::Array && plugins.type != Json::Object) return std::nullopt;
    std::set<std::string> cloned;
    for (const Json &p : plugins.items) {
        if (!p.is_object()) return std::nullopt;
        cloned.insert(word(p["clonedFrom"]));
    }
    std::string out;
    for (const Json &p : plugins.items) {
        const bool wanted = verb == "enable" ? !yes(p, "enabled")
                          : verb == "disable" ? yes(p, "canDisable") && yes(p, "enabled")
                          : verb == "clone" ? yes(p, "firstParty") && !cloned.contains(word(p["id"]))
                          : !yes(p, "firstParty");
        if (!wanted) continue;
        std::string name = word(p["name"]), id = word(p["id"]);
        if (name == "Entropy menu") name = "Main menu";
        if (name == "Entropy update") name = "Update";
        if (id.starts_with("entropy.")) id.erase(0, 8);
        ((((out += "\U000f0431\t") += name) += '\t') += id) += '\n';
    }
    return out;
}

std::string shell_quoted(std::string_view text) {
    if (text.empty()) return "''";
    const bool control = std::ranges::any_of(text, [](char c) { return (c >= 0 && c < 32) || c == 127; });
    std::string out;
    if (control) {
        out = "$'";
        for (char c : text) {
            constexpr std::string_view from = "\a\b\t\n\v\f\r\x1b", to = "abtnvfrE";
            if (const std::size_t at = from.find(c); at != std::string_view::npos) (out += '\\') += to[at];
            else if ((c >= 0 && c < 32) || c == 127) {
                const unsigned v = static_cast<unsigned char>(c);
                out += '\\';
                for (unsigned shift : {6U, 3U, 0U}) out += static_cast<char>('0' + (v >> shift & 7U));
            } else {
                if (c == '\\' || c == '\'') out += '\\';
                out += c;
            }
        }
        return out += '\'';
    }
    constexpr std::string_view special = " !\"$&'()*,;<>?[\\]^`{|}";
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (special.contains(c) || (c == '#' && i == 0) || (c == '~' && (i == 0 || text[i - 1] == ':' || text[i - 1] == '='))) out += '\\';
        out += c;
    }
    return out;
}

bool terminal_exec(std::string_view line) {
    for (std::string_view name : {std::string_view("$TERMINAL"), std::string_view("xdg-terminal-exec")})
        for (std::size_t at = line.find(name); at != std::string_view::npos; at = line.find(name, at + 1)) {
            std::size_t i = at + name.size();
            if ((at && !entropy::is_space(line[at - 1])) || i >= line.size() || !entropy::is_space(line[i])) continue;
            for (std::size_t e = line.find("-e", i + 1); e != std::string_view::npos; e = line.find("-e", e + 1))
                if (e + 2 == line.size() || entropy::is_space(line[e + 2])) return true;
        }
    return false;
}

// ---- mimeapps.list -----------------------------------------------------------------------------------------------------------
namespace {

constexpr std::string_view defaults = "[Default Applications]";

std::string_view blank_trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}
std::string_view without_cr(std::string_view s) {
    if (s.ends_with('\r')) s.remove_suffix(1);
    return s;
}
struct Canon {
    std::map<std::string, std::string, std::less<>> alias;
    std::set<std::string, std::less<>> wanted;
    explicit Canon(const Mime &m) {
        for (const auto &[from, to] : m.aliases) alias[from] = to;
        for (const auto &t : m.types) wanted.insert((*this)(t));
    }
    std::string operator()(std::string_view type) const {
        const auto at = alias.find(type);
        return at == alias.end() ? std::string(type) : at->second;
    }
};

}

std::string mime_types_of(std::string_view desktop) {
    std::string out;
    for (std::string_view line : lines(desktop)) {
        if (!line.starts_with("MimeType=")) continue;
        for (std::string_view rest = line.substr(9);; rest.remove_prefix(1)) {
            const std::string_view type = rest.substr(0, rest.find(';'));
            if (!type.empty()) (out += type) += '\n';
            rest.remove_prefix(type.size());
            if (rest.empty()) break;
        }
    }
    return out;
}

std::string mime_list(const Mime &mime, std::string_view older, std::string_view list) {
    const Canon canon(mime);
    // Of each file: the types in the order they came first, and the app of their last line.
    struct Seen {
        std::vector<std::string> keys;
        std::map<std::string, std::string> last;
    };
    std::array<Seen, 2> seen;
    const std::vector<std::string_view> kept = lines(list);
    std::vector<std::string> type_of(kept.size());
    for (std::size_t file = 0; file < 2; ++file) {
        std::string_view section;
        const auto all = file ? kept : lines(older);
        for (std::size_t i = 0; i < all.size(); ++i) {
            const std::string_view line = all[i], header = blank_trimmed(without_cr(line));
            if (header.starts_with('[')) section = header;
            const std::size_t equals = line.find('=');
            if (section != defaults || equals == std::string_view::npos) continue;
            const std::string type(blank_trimmed(line.substr(0, equals)));
            if (!canon.wanted.contains(canon(type))) continue;
            std::string_view app = without_cr(line).substr(equals + 1);
            app = blank_trimmed(app.substr(0, app.find(';')));
            Seen &here = seen.at(file);
            if (file) type_of[i] = canon(type);
            if (!here.last.contains(type)) here.keys.push_back(type);
            here.last[type] = app;
        }
    }
    auto chosen_in = [&](const Seen &s) {
        std::map<std::string, bool> out;
        for (const auto &key : s.keys) {
            const std::string &app = s.last.at(key);
            out.try_emplace(canon(key), app != "nvim.desktop" && app != "plain.desktop" && app != mime.handler);
        }
        return out;
    };
    std::set<std::string> keep;
    if (mime.unless_chosen) {
        const auto before = chosen_in(seen[0]), now = chosen_in(seen[1]);
        for (const auto &[type, chosen] : now)
            if (chosen) keep.insert(type);
        for (const auto &[type, chosen] : before)
            if (chosen && !now.contains(type)) keep.insert(type);
    }
    std::string out;
    bool added = false;
    for (std::size_t i = 0; i < kept.size(); ++i) {
        if (!type_of[i].empty() && !keep.contains(type_of[i])) continue;
        (out += kept[i]) += '\n';
        if (added || blank_trimmed(without_cr(kept[i])) != defaults) continue;
        added = true;
        for (const auto &type : mime.types)
            if (!keep.contains(canon(type))) (((out += type) += '=') += mime.handler) += '\n';
        if (out.size() > 32U << 20U) break;
    }
    return out;
}

std::string mime_cleared(const Mime &mime, std::string_view desktop_list) {
    const Canon canon(mime);
    std::string out;
    std::string_view section;
    for (std::string_view line : lines(desktop_list)) {
        const std::string_view bare = without_cr(line), header = blank_trimmed(bare);
        if (header.starts_with('[')) section = header;
        const std::size_t equals = bare.find('=');
        if (section == defaults && equals != std::string_view::npos && canon.wanted.contains(canon(blank_trimmed(bare.substr(0, equals))))) continue;
        (out += line) += '\n';
    }
    return out;
}

}
