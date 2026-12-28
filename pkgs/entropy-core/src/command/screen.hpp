// Author: etonedemid
// How the command talks: the same colors, columns and folding as entropy/ui.py. What is said is kept until it is whole.
#pragma once
#include "letters.hpp"
#include "python.hpp"
#include <cmath>
#include <map>
#include <sys/ioctl.h>

namespace command {

// NAME from the environment: nothing when it is not set, which is not the same as empty. Python takes what is too long for us.
inline std::optional<std::string> variable(const char *name) {
    const char *found = std::getenv(name);
    if (!found) return std::nullopt;
    const std::string_view value(found);
    if (value.size() > (1U << 16U)) hand_over();
    return std::string(value);
}

inline std::string home() {
    std::string found = variable("HOME").value_or("");
    if (!found.starts_with('/')) hand_over();
    while (found.size() > 1 && found.ends_with('/')) found.pop_back();
    return found;
}

inline std::string with_digits(double value, int digits) {
    std::array<char, 400> room{};
    auto [end, error] = std::to_chars(room.data(), std::to_address(room.end()), value, std::chars_format::fixed, digits);
    return error == std::errc() ? std::string(room.data(), end) : std::string();
}
// The shortest text that reads as VALUE again, as Python's repr.
inline std::string shortest(double value) {
    std::array<char, 400> room{};
    auto [end, error] = std::to_chars(room.data(), std::to_address(room.end()), value, std::chars_format::fixed);
    if (error != std::errc() || !(std::fabs(value) < 1e15) || (value != 0 && std::fabs(value) < 1e-3)) hand_over();
    std::string out(room.data(), end);
    return out.contains('.') ? out : out + ".0";
}
inline std::string size_of(double n) {
    for (std::string_view unit : {" B", " KB", " MB"}) {
        if (n < 1000) return with_digits(n, 0) + std::string(unit);
        n /= 1024;
    }
    return n < 1000 ? with_digits(n, 1) + " GB" : with_digits(n / 1024, 1) + " TB";
}
// 12345 is 12,345.
inline std::string count_of(std::size_t n, std::string_view one, std::string_view many) {
    std::string digits = std::to_string(n);
    for (std::size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
    return digits + " " + std::string(n == 1 ? one : many);
}

inline double now() {
    timespec t{};
    ::clock_gettime(CLOCK_REALTIME, &t);
    return static_cast<double>(t.tv_sec) + 1e-9 * static_cast<double>(t.tv_nsec);
}
inline std::string ago(long then) {
    const long s = std::max(0L, static_cast<long>(now() - static_cast<double>(then)));
    if (s < 60) return "just now";
    if (s < 3600) return std::to_string(s / 60) + " min ago";
    if (s < 86400) return std::to_string(s / 3600) + " h ago";
    return std::to_string(s / 86400) + (s / 86400 > 1 ? " days ago" : " day ago");
}
inline std::string when(long then) {
    const time_t a = then, b = ::time(nullptr);
    tm at{}, today{};
    if (!::localtime_r(&a, &at) || !::localtime_r(&b, &today)) hand_over();
    const bool same = at.tm_year == today.tm_year;
    std::array<char, 64> room{};
    // Months in English: nobody here calls setlocale().
    const std::size_t n = same && at.tm_yday == today.tm_yday ? ::strftime(room.data(), room.size(), "today %H:%M", &at)
                        : same ? ::strftime(room.data(), room.size(), "%b %e %H:%M", &at) : ::strftime(room.data(), room.size(), "%Y-%m-%d", &at);
    return {room.data(), n};
}

using Cells = std::vector<std::string>;

class Screen {
    std::string text;
    bool color, color_of_errors;
    std::optional<std::string> box;
    std::optional<long> across;

    static bool colored(int fd) {
        const bool plain = variable("NO_COLOR").has_value();
        if (variable("CLICOLOR_FORCE").value_or("0") != "0" && !plain) return true;
        return !plain && variable("TERM").value_or("") != "dumb" && ::isatty(fd);
    }
    // A title's box in the theme's colors, which entropy-theme leaves in this file.
    std::string title_ink() {
        if (box) return *box;
        const std::string usual = "38;2;4;2;2;48;2;224;20;20";
        auto found = read_file(home() + "/.local/state/entropy/look/palette", 1U << 16U);
        if (!found) return usual;
        if (!is_plain(*found)) hand_over();
        std::map<std::string_view, std::string_view> values;
        for (std::string_view line : lines(*found))
            if (auto at = trim(line).find('='); at != line.npos) values[trim(line).substr(0, at)] = trim(line).substr(at + 1);
        std::string out;
        for (auto [name, code] : {std::pair("hot-text", "38;2"), std::pair("hot", ";48;2")}) {
            auto value = values.find(name);
            if (value == values.end()) return usual;
            const std::string_view hex = value->second;
            if (hex.size() != 7) hand_over();
            out += code;
            for (std::size_t i = 1; i < 7; i += 2) {
                auto part = number<unsigned>(hex.substr(i, 2), 16);
                if (!part) hand_over();
                out += ";" + std::to_string(*part);
            }
        }
        return *(box = out);
    }
public:
    static constexpr std::string_view pad = "         ";    // what has no state stands where the text does

    Screen() : color(colored(1)), color_of_errors(colored(2)) {}

    static std::string ink(std::string_view code, std::string_view what, bool on) {
        return on ? "\033[" + std::string(code) + "m" + std::string(what) + "\033[0m" : std::string(what);
    }
    [[nodiscard]] std::string pale(std::string_view what) const { return ink("37", what, color); }
    [[nodiscard]] std::string dim(std::string_view what) const { return ink("90", what, color); }
    [[nodiscard]] std::string bad(std::string_view what) const { return ink("31", what, color); }
    [[nodiscard]] bool colors() const { return color; }

    void line(std::string_view what = {}) { (text += what) += '\n'; }
    void head(std::string_view what) { line("$ " + std::string(what)); }
    void title(std::string_view name, std::string_view after = {}) {
        line((color ? ink(title_ink(), " " + std::string(name) + " ", true) : std::string(name)) + (after.empty() ? "" : "  " + dim(after)));
    }
    [[nodiscard]] std::string meter(double share) const {
        const long cells = 20, full = std::clamp(static_cast<long>(share * static_cast<double>(cells) + 0.5), 0L, cells);
        return "[" + (full ? pale(std::string(static_cast<std::size_t>(full), '#')) : "") +
               (full < cells ? dim(std::string(static_cast<std::size_t>(cells - full), '-')) : "") + "]";
    }
    // The foot of a screen: what one can type next.
    void keys(const std::vector<std::pair<std::string, std::string>> &pairs) {
        line();
        for (const auto &[what, does] : pairs) line(std::string(pad) + pale(what) + std::string(std::max<std::size_t>(1, 30 - std::min<std::size_t>(30, count_letters(what))), ' ') + dim(does));
    }

    // How wide the terminal is, by COLUMNS or by asking it; 100 when nobody says.
    long columns() {
        if (across) return *across;
        const std::string said = variable("COLUMNS").value_or("");
        auto wide = number<long>(said);
        if (!wide && (!is_ascii(said) || std::ranges::any_of(said, is_digit))) hand_over();     // " 80" and "8_0" are numbers in Python
        if (!wide || *wide <= 0) {
            winsize size{};
            wide = !::ioctl(1, TIOCGWINSZ, &size) && size.ws_col ? size.ws_col : 100;
        }
        return *(across = *wide);
    }
    // TEXT in the column after the state, folded there when a terminal is too narrow for it.
    std::vector<std::string> under(std::string_view what, int fd = 1) {
        const long wide = ::isatty(fd) ? columns() - static_cast<long>(pad.size()) : 0;
        if (wide < 20) return {std::string(pad) + std::string(what)};
        if (must(width(what)) <= static_cast<std::size_t>(wide)) return {std::string(pad) + std::string(what)};
        auto out = wrap(what, static_cast<std::size_t>(wide));
        if (out.empty()) hand_over();
        for (auto &part : out) part.insert(0, pad);
        return out;
    }
    // One line of the log: its state, then what there is to say.
    void log(std::string_view state, std::string_view what) {
        auto parts = under(what);
        parts.front().replace(0, pad.size(), std::string(state) + " ");
        for (const auto &part : parts) line(part);
    }
    void done(std::string_view what) { log("[  OK  ]", what); }
    void note(std::string_view what) { for (const auto &part : under(what)) line(dim(part)); }

    // Rows of cells as lines whose columns line up; the column RIGHT to the right.
    std::vector<std::string> align(const std::vector<Cells> &rows, std::string_view indent, std::size_t right = std::string::npos) {
        std::vector<std::string> out;
        if (rows.empty()) return out;
        std::vector<std::size_t> wide(rows.front().size());
        for (const auto &row : rows)
            for (std::size_t i = 0; i < wide.size(); ++i) wide[i] = std::max(wide[i], must(width(row.at(i))));
        for (const auto &row : rows) {
            std::string all(indent);
            for (std::size_t i = 0; i < wide.size(); ++i) {
                const std::string space(wide[i] - must(width(row.at(i))), ' ');
                if (i) all += "  ";
                all += i == right ? space + row.at(i) : row.at(i) + space;
            }
            while (all.ends_with(' ')) all.pop_back();
            out.push_back(std::move(all));
        }
        return out;
    }
    void table(const std::vector<Cells> &rows, std::string_view indent, std::size_t right = std::string::npos) {
        for (const auto &row : align(rows, indent, right)) line(row);
    }

    // An error the person should read: what happened, and what to do next.
    int complain(std::string_view what, std::string_view hint, int code) {
        auto parts = under(what, 2);
        std::string said = ink("37", "[FAILED]", color_of_errors) + " " + parts.front().substr(pad.size()) + "\n";
        for (std::size_t i = 1; i < parts.size(); ++i) said += parts[i] + "\n";
        if (!hint.empty()) for (const auto &part : under(hint, 2)) said += ink("90", part, color_of_errors) + "\n";
        (void)write_all(2, said, "the error");
        return code;
    }
    // Everything at once. A reader that left early is no error; nothing taken at all, on a full disk for one, Python explains.
    int show(int code) {
        std::signal(SIGPIPE, SIG_IGN);
        std::string_view rest = text;
        while (!rest.empty()) {
            const ssize_t n = ::write(1, rest.data(), rest.size());
            if (n < 0 && try_again(1)) continue;
            if (n < 0 && errno == EPIPE) return 0;
            if (n < 0 && rest.size() == text.size()) { std::signal(SIGPIPE, SIG_DFL); hand_over(); }
            if (n < 0) return 1;
            rest.remove_prefix(static_cast<std::size_t>(n));
        }
        return code;
    }
};

}
