// Author: etonedemid
#include "parse.hpp"
#include <algorithm>
#include <cmath>
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <set>

using namespace entropy;

namespace moves {
namespace {

constexpr long long huge = 1'000'000'000;     // no screen, window or region is this wide: sums of them cannot overflow

std::optional<Json> json(std::string_view text) { return Json::parse(text); }
// A whole number of a size we take.
std::optional<long long> whole(const Json &v) {
    if (v.type != Json::Number) return std::nullopt;
    const double n = v.num();
    if (!std::isfinite(n) || n != std::floor(n) || std::abs(n) > static_cast<double>(huge)) return std::nullopt;
    return static_cast<long long>(n);
}

std::vector<std::string_view> pieces(std::string_view text, char at) {
    std::vector<std::string_view> out;
    for (;;) {
        const auto end = text.find(at);
        out.push_back(text.substr(0, end));
        if (end == std::string_view::npos) return out;
        text.remove_prefix(end + 1);
    }
}
// Keys can be letters of the person's own keyboard: Latin, Greek and Cyrillic, as awk's toupper() writes them.
long upper(long c) {
    if (c < 0x80) return static_cast<unsigned char>(to_upper(static_cast<char>(c)));
    if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if (c == 0xFF) return 0x178;
    const bool even_is_small = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
    if (c >= 0x100 && c <= 0x17E && c != 0x131 && c != 0x138 && c != 0x149 && c % 2 == (even_is_small ? 0 : 1)) return c - 1;
    return c;
}
std::string upper(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t at = i;
        if (const long c = utf8_next(text, i); c < 0) out += text.at(at);       // no letter at all: as it is
        else utf8_put(out, upper(c));
    }
    return out;
}
void joined(std::string &text, std::string_view part, std::string_view with) {
    if (!text.empty()) text += with;
    text += part;
}
// "%-32s → %s\n", which counts letters and not bytes.
void record(std::string &out, std::string_view keys, std::string_view what) {
    const auto letters = static_cast<std::size_t>(std::ranges::count_if(keys, [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
    out += keys;
    out.append(letters < 32 ? 32 - letters : 0, ' ');
    ((out += " → ") += what) += '\n';
}

// ---- tmux
std::string tmux_key(std::string_view key) {
    std::string plain(key);
    std::erase(plain, '\\');
    auto parts = pieces(plain, '-');
    // The minus key itself, alone or behind its modifiers: awk's split made it vanish.
    if (parts.size() >= 2 && parts.back().empty() && parts.at(parts.size() - 2).empty()) {
        parts.pop_back();
        parts.back() = "-";
    }
    std::string text;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::string_view part = parts.at(i);
        const bool modifier = i + 1 < parts.size();
        std::string word;
        if (modifier && part == "C") word = "CTRL";
        else if (modifier && part == "M") word = "ALT";
        else if (modifier && part == "S") word = "SHIFT";
        else if (part == "Space") word = "SPACE";
        else if (part == "BSpace") word = "BACKSPACE";
        else if (part == "BTab") word = "SHIFT + TAB";
        else if (part == "PPage") word = "PAGE UP";
        else if (part == "NPage") word = "PAGE DOWN";
        else if (part == "DC") word = "DELETE";
        else if (part == "IC") word = "INSERT";
        else if (parts.size() == 1 && part.size() == 1 && is_lower(part.front())) word = part;
        else word = upper(part);
        if (!text.empty()) text += " + ";
        text += word;
    }
    return text;
}
std::string tmux_table(std::string_view table) {
    if (table == "copy-mode-vi" || table == "copy-mode") return "COPY MODE";
    if (table == "prefix") return "PREFIX";
    std::string out(table);
    std::ranges::replace(out, '-', ' ');
    return upper(out);
}
constexpr bool is_blank(char c) { return c == ' ' || c == '\t'; }
std::string_view blank_left(std::string_view s) {
    while (!s.empty() && is_blank(s.front())) s.remove_prefix(1);
    return s;
}
std::string_view field(std::string_view &rest) {
    rest = blank_left(rest);
    std::size_t end = 0;
    while (end < rest.size() && !is_blank(rest.at(end))) ++end;
    const auto out = rest.substr(0, end);
    rest.remove_prefix(end);
    return out;
}

// ---- herdr
std::string_view space_left(std::string_view s) { return trim_left(s); }
// Up to a "#" that stands in no quotes.
std::string_view without_comment(std::string_view value) {
    char quote = 0;
    for (std::size_t i = 0; i < value.size(); ++i) {
        const char c = value.at(i);
        if (!quote && (c == '"' || c == '\'')) quote = c;
        else if (quote && c == quote) quote = 0;
        if (c == '#' && !quote) return value.substr(0, i);
    }
    return value;
}
bool is_binding_value(std::string_view value) {
    value = trim(without_comment(value));
    if (value.empty()) return false;
    std::string rest;
    char quote = 0;
    for (char c : value) {
        if (!quote && (c == '"' || c == '\'')) quote = c;
        else if (!quote) rest += c;
        else if (c == quote) quote = 0;
    }
    if (quote) return false;
    if (rest.empty()) return true;
    return rest.size() >= 2 && rest.front() == '[' && rest.back() == ']'
        && std::ranges::all_of(std::string_view(rest).substr(1, rest.size() - 2), [](char c) { return c == ',' || is_space(c); });
}
std::string combo_text(std::string_view value) {
    value = without_comment(value);
    std::string text, part;
    char quote = 0;
    for (char c : value) {
        if (!quote) {
            if (c == '"' || c == '\'') { quote = c; part.clear(); }
        } else if (c == quote) {
            quote = 0;
            if (part.empty()) continue;
            std::string keys;
            for (std::string_view key : pieces(part, '+')) joined(keys, upper(key), " + ");
            joined(text, keys, " / ");
        } else part += c;
    }
    return text;
}
struct Assignment {
    std::string_view action, value;
};
// ^[a-z_]+[[:space:]]*=
std::optional<Assignment> assignment(std::string_view line) {
    std::size_t end = 0;
    while (end < line.size() && (is_lower(line.at(end)) || line.at(end) == '_')) ++end;
    if (!end) return std::nullopt;
    const auto rest = space_left(line.substr(end));
    if (!rest.starts_with('=')) return std::nullopt;
    return Assignment{line.substr(0, end), space_left(rest.substr(1))};
}
class Bindings {
    std::vector<std::string> order;
    std::set<std::string, std::less<>> seen;
    std::map<std::string, std::string, std::less<>> combos;
public:
    void remember(std::string_view action) {
        if (seen.emplace(action).second) order.emplace_back(action);
    }
    void bind(std::string_view action, std::string_view value) {
        std::string combo = combo_text(value);
        if (combo.empty()) return;
        if (action.starts_with("navigate_")) combo.insert(0, "NAVIGATE + ");
        remember(action);
        combos.insert_or_assign(std::string(action), std::move(combo));
    }
    void unbind(std::string_view action) { combos.erase(std::string(action)); }
    [[nodiscard]] std::string records() const {
        std::string out;
        if (auto at = combos.find("prefix"); at != combos.end()) record(out, "PREFIX", at->second);
        for (const auto &action : order) {
            const auto at = combos.find(action);
            if (action == "prefix" || at == combos.end()) continue;
            std::string what(action.starts_with("navigate_") ? std::string_view(action).substr(9) : std::string_view(action));
            std::ranges::replace(what, '_', ' ');
            if (!what.empty()) what.front() = to_upper(what.front());
            record(out, at->second, what);
        }
        return out;
    }
};

}

std::vector<std::string> layouts_of(std::string_view file, std::string_view name) {
    std::vector<std::string> out;
    for (std::string_view line : lines(file))
        if (line.size() > name.size() + 1 && line.starts_with(name) && line.at(name.size()) == ' ') out.emplace_back(line.substr(name.size() + 1));
    return out;
}

std::string workspace_in(std::string_view answer) {
    for (std::string_view line : lines(answer)) {
        if (!line.starts_with("workspace ")) continue;
        line.remove_prefix(10);
        if (line.starts_with("ID ")) line.remove_prefix(3);
        const std::size_t start = line.starts_with('-') ? 1 : 0;
        std::size_t end = start;
        while (end < line.size() && is_digit(line.at(end))) ++end;
        if (end > start && end < line.size() && line.at(end) == ' ') return std::string(line.substr(0, end));
    }
    return {};
}

std::string option_bool(std::string_view answer) {
    const auto v = json(answer);
    if (!v || !v->find("bool") || (*v)["bool"].type != Json::Bool) return {};
    return (*v)["bool"].flag ? "true" : "false";
}

std::optional<long long> focused_height(std::string_view answer) {
    std::string_view height;
    for (std::string_view line : lines(answer)) {
        if (line.starts_with("Monitor ")) { height = {}; continue; }
        if (line.empty() || !is_space(line.front())) continue;
        const std::string_view rest = trim_left(line);
        std::size_t x = 0;
        while (x < rest.size() && is_digit(rest.at(x))) ++x;
        if (x && x < rest.size() && rest.at(x) == 'x') {
            std::size_t end = x + 1;
            while (end < rest.size() && is_digit(rest.at(end))) ++end;
            if (end > x + 1 && end < rest.size() && rest.at(end) == '@') height = rest.substr(x + 1, end - x - 1);
        }
        if (!rest.starts_with("focused:") || !trim(rest.substr(8)).starts_with("yes")) continue;
        const auto n = number<long long>(height);
        return n && *n > 0 && *n <= huge ? n : std::nullopt;
    }
    return std::nullopt;
}

std::vector<Device> video_devices(std::string_view list) {
    std::vector<Device> out;
    std::string_view name;
    std::size_t group = 0;
    for (std::string_view line : lines(list)) {
        if (!line.empty() && !is_space(line.front())) name = line, ++group;
        else if (const auto path = trim_left(line); path.starts_with("/dev/video")) out.push_back({std::string(path), std::string(name), group});
        if (out.size() >= 256) break;
    }
    return out;
}

bool takes_pictures(std::string_view info) {
    bool inside = false, found = false, pipeline = false;
    for (std::string_view line : lines(info)) {
        const std::string_view text = trim_left(line);
        if (text.starts_with("Device Caps") && trim_left(text.substr(11)).starts_with(':')) { inside = true; continue; }
        found |= inside && text.starts_with("Video Capture");
        pipeline |= inside && text.starts_with("I/O MC");
    }
    return found && !pipeline;
}

std::optional<Overlay> webcam_window(std::string_view clients) {
    const auto all = json(clients);
    if (!all) return std::nullopt;
    for (const Json &client : all->items) {
        if (!client["title"].is_string() || client["title"].text != "WebcamOverlay") continue;
        const Json &size = client["size"];
        if (size.items.size() < 2 || !client["address"].is_string()) return std::nullopt;
        const auto width = whole(size.items.at(0)), height = whole(size.items.at(1)), monitor = whole(client["monitor"]);
        const std::string &address = client["address"].text;
        // It goes into a line of Lua: an address and nothing else.
        if (!address.starts_with("0x") || address.size() < 3 || !std::ranges::all_of(std::string_view(address).substr(2), [](char c) { return hex_digit(c) >= 0; })) return std::nullopt;
        if (!width || !height || !monitor || *width <= 0 || *height <= 0 || *monitor < 0) return std::nullopt;
        return Overlay{address, *width, *height, *monitor};
    }
    return std::nullopt;
}

std::optional<Area> monitor_area(std::string_view monitors, long long id) {
    const auto all = json(monitors);
    if (!all) return std::nullopt;
    for (const Json &m : all->items) {
        if (whole(m["id"]) != id) continue;
        const bool rotated = whole(m["transform"]).value_or(0) % 2 == 1;
        const auto x = whole(m["x"]), y = whole(m["y"]), width = whole(m["width"]), height = whole(m["height"]);
        const double scale = m["scale"].num();
        if (!x || !y || !width || !height || *width < 0 || *height < 0 || !(scale >= 0.01 && scale <= 100)) return std::nullopt;
        const auto scaled = [&](long long n) { return static_cast<long long>(std::floor(static_cast<double>(n) / scale)); };
        return Area{*x, *y, scaled(rotated ? *height : *width), scaled(rotated ? *width : *height)};
    }
    return std::nullopt;
}

std::optional<Area> recorded_region(std::string_view text) {
    while (text.ends_with('\n')) text.remove_suffix(1);
    const auto take = [&](char until, bool negative) -> std::optional<long long> {
        const auto end = until ? text.find(until) : text.size();
        if (end == std::string_view::npos) return std::nullopt;
        const auto part = text.substr(0, end);
        text.remove_prefix(std::min(text.size(), end + 1));
        const auto digits = negative && part.starts_with('-') ? part.substr(1) : part;
        if (digits.empty() || !std::ranges::all_of(digits, is_digit)) return std::nullopt;
        const auto n = number<long long>(part);
        return n && *n <= huge && *n >= -huge ? n : std::nullopt;
    };
    const auto width = take('x', false), height = take('+', false), x = take('+', true), y = take(0, true);
    if (!width || !height || !x || !y) return std::nullopt;
    return Area{*x, *y, *width, *height};
}

Area placed(std::string_view action, const Overlay &now, const Area &anchor) {
    constexpr long long margin = 40;
    // A tall, narrow region cannot hold sizes taken from its height: the largest is 3/10 of it wide.
    long long scale = anchor.height;
    const long long room = anchor.width - 2 * margin;
    if (room > 0 && scale * 3 / 10 > room) scale = room * 10 / 3;
    struct Size { long long width, height; };
    const auto of = [](long long height) { return Size{(height * 8 + 4) / 9, height}; };
    const Size small = of((scale * 9 + 25) / 50), medium = of((scale + 2) / 4), large = of((scale * 27 + 40) / 80);
    Size to{now.width, now.height};
    if (action == "small") to = small;
    else if (action == "medium" || action == "reset") to = medium;
    else if (action == "large") to = large;
    else if (action == "smaller") {
        for (const Size s : {large, medium, small})
            if (s.width < now.width) { to = s; break; }
    } else if (action == "larger") {
        for (const Size s : {small, medium, large})
            if (s.width > now.width) { to = s; break; }
    }
    return {std::max(anchor.x + anchor.width - to.width - margin, anchor.x + margin), std::max(anchor.y + anchor.height - to.height - margin, anchor.y + margin), to.width, to.height};
}

Lock lock_state(std::string_view status) {
    const auto v = json(status);
    if (!v) return Lock::idle;
    const auto yes = [&](std::string_view key) { return (*v)[key].type == Json::Bool && (*v)[key].flag; };
    return yes("secure") ? Lock::secure : yes("requested") ? Lock::locking : Lock::idle;
}

long long budget_ms(std::string_view busctl) {
    busctl = trim(busctl);
    const auto word = busctl.substr(busctl.rfind(' ') + 1);
    auto window = number<std::uint64_t>(word).value_or(0);
    if (!window) window = 5'000'000;        // logind's own default, when its window cannot be read
    const auto ms = static_cast<long long>(std::min<std::uint64_t>(window / 1000, huge));
    const long long left = ms - std::max(ms / 5, 1000LL);
    // A window of a second or less would leave no time to ask at all, and the lock would never be asked for.
    return std::min(std::max(left, std::clamp(ms / 2, 100LL, 500LL)), budget_cap_ms);
}

std::string tmux_records(std::string_view listed) {
    std::string out, prefix, second;
    bool header = false;
    for (std::string_view line : lines(listed)) {
        std::string_view rest = line;
        const auto first = field(rest), next = field(rest);
        if ((first == "prefix" || first == "prefix2") && !next.empty() && blank_left(rest).empty()) {
            (first == "prefix" ? prefix : second) = next;
            continue;
        }
        if (!header) {
            std::string what = tmux_key(prefix);
            if (!second.empty() && second != "None") (what += " / ") += tmux_key(second);
            record(out, "PREFIX", what);
            header = true;
        }
        // sub(/^[^ ]+ +[^ ]+ +/, ""): where that does not fit, the whole line is the note.
        std::string_view note = line;
        const auto a = line.find(' '), b = a == std::string_view::npos || !a ? std::string_view::npos : line.find_first_not_of(' ', a);
        const auto c = b == std::string_view::npos ? b : line.find(' ', b);
        const auto d = c == std::string_view::npos ? c : line.find_first_not_of(' ', c);
        if (c != std::string_view::npos) note = d == std::string_view::npos ? std::string_view() : line.substr(d);
        std::string keys = tmux_key(next);
        if (first != "root") keys = tmux_table(first) + " + " + keys;
        record(out, keys, note);
    }
    return out;
}

// A file that sources others or runs commands as it loads may say something else tomorrow with the same text.
bool tmux_cacheable(std::string_view config) {
    for (std::string_view line : lines(config)) {
        const std::string_view text = trim_left(line);
        if (text.empty() || text.starts_with('#')) continue;
        if (text.starts_with('%')) return false;
        std::string all(line);
        replace_all(all, "\\;", "\x01");
        for (std::string_view command : pieces(all, ';')) {
            command = trim_left(command);
            std::size_t end = 0;
            while (end < command.size() && !is_space(command.at(end))) ++end;
            if (end == command.size()) continue;
            const auto word = command.substr(0, end);
            if (word == "source" || word == "source-file" || word == "if" || word == "if-shell" || word == "run" || word == "run-shell") return false;
        }
    }
    return true;
}

std::string herdr_records(std::string_view defaults, std::string_view config) {
    Bindings bindings;
    bool inside = false;
    // Every line of the default settings is a comment, the sections' too.
    for (std::string_view line : lines(defaults)) {
        if (const auto text = space_left(line); text.starts_with('#')) line = space_left(text.substr(1));
        if (line.starts_with("[[keys.command]]")) { inside = false; continue; }
        if (line.starts_with('[')) { inside = line.starts_with("[keys]"); continue; }
        const auto set = inside ? assignment(line) : std::nullopt;
        if (!set || !is_binding_value(set->value)) continue;
        // One that is unbound keeps its place in the list, for when the person binds it.
        bindings.remember(set->action);
        bindings.bind(set->action, set->value);
    }
    inside = false;
    for (std::string_view line : lines(config)) {
        if (line.starts_with("[[keys.command]]")) { inside = false; continue; }
        if (line.starts_with('[')) { inside = line.starts_with("[keys]"); continue; }
        const auto set = inside ? assignment(space_left(line)) : std::nullopt;
        if (!set || !is_binding_value(set->value)) continue;
        if (combo_text(set->value).empty()) bindings.unbind(set->action);
        else bindings.bind(set->action, set->value);
    }
    return bindings.records();
}

namespace {
// Takes two columns of a letter grid: East Asian wide letters and most pictures.
bool wide(long c) {
    return (c >= 0x1100 && c <= 0x115f) || (c >= 0x2e80 && c <= 0x303e) || (c >= 0x3041 && c <= 0x33ff) || (c >= 0x3400 && c <= 0x4dbf)
        || (c >= 0x4e00 && c <= 0x9fff) || (c >= 0xa000 && c <= 0xa4cf) || (c >= 0xac00 && c <= 0xd7a3) || (c >= 0xf900 && c <= 0xfaff)
        || (c >= 0xfe30 && c <= 0xfe4f) || (c >= 0xff00 && c <= 0xff60) || (c >= 0xffe0 && c <= 0xffe6) || (c >= 0x1f300 && c <= 0x1f64f)
        || (c >= 0x1f900 && c <= 0x1f9ff) || (c >= 0x20000 && c <= 0x3fffd);
}
// Takes none, or turns the text around: control characters, combining marks and the invisible ones.
bool unseen(long c) {
    return c < 0x20 || (c >= 0x7f && c < 0xa0) || c == 0xad || (c >= 0x300 && c <= 0x36f) || (c >= 0x200b && c <= 0x200f)
        || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || (c >= 0x20d0 && c <= 0x20ff) || (c >= 0xd800 && c < 0xe000)
        || (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0xfe20 && c <= 0xfe2f) || c == 0xfeff || (c >= 0xfff0 && c <= 0xffff) || c >= 0xe0000;
}
}

std::string saver_text(std::string_view file) {
    file = file.substr(0, saver_read);
    if (file.contains('\0')) return "";
    struct Row {
        std::vector<long> cells;        // -1: the second column of a wide letter
    };
    std::vector<Row> rows(1);
    for (std::size_t at = 0; at < file.size();) {
        const long c = utf8_next(file, at);
        if (c == '\n') {
            if (rows.size() == saver_rows) break;
            rows.emplace_back();
            continue;
        }
        std::vector<long> &row = rows.back().cells;
        if (c == 0x1b) {
            // "ESC [ ... letter" of colored ASCII art.
            if (at < file.size() && file.at(at) == '[')
                for (++at; at < file.size() && file.at(at) != '\n';)
                    if (const char end = file.at(at++); end >= '@' && end <= '~') break;
            continue;
        }
        if (c == '\t') {
            do
                if (row.size() < saver_columns) row.push_back(' ');
                else break;
            while (row.size() % 8);
            continue;
        }
        if (c < 0 || unseen(c)) continue;
        const bool two = wide(c);
        if (row.size() + (two ? 2U : 1U) > saver_columns) continue;
        const bool blank = c == 0x3000 || c == 0xa0 || (c >= 0x2000 && c <= 0x200a);
        row.push_back(blank ? ' ' : c);
        if (two) row.push_back(blank ? ' ' : -1);
    }
    std::size_t indent = saver_columns, first = rows.size(), last = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        std::vector<long> &row = rows.at(i).cells;
        while (!row.empty() && row.back() == ' ') row.pop_back();
        if (row.empty()) continue;
        first = std::min(first, i);
        last = i;
        std::size_t lead = 0;
        while (lead < row.size() && row.at(lead) == ' ') ++lead;
        indent = std::min(indent, lead);
    }
    std::string out;
    for (std::size_t i = first; i <= last && i < rows.size(); ++i) {
        if (i != first) out += '\n';
        const std::vector<long> &row = rows.at(i).cells;
        for (std::size_t at = indent; at < row.size(); ++at)
            if (row.at(at) < 0) out += '\x01';
            else utf8_put(out, row.at(at));
    }
    return out;
}

}
