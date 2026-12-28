// Author: etonedemid
// What going back says while it is at it. The front's Screen keeps all until the end and leaves to Python what it is not sure of; from the
// first change on neither is possible, so nothing here gives up: every letter has a width, and a reader that is gone is only noted.
#pragma once
#include "../command/screen.hpp"
#include "wide.hpp"

namespace command {

// An error the person should read: what happened, and what to do next.
struct Stop {
    std::string text, hint{};
    int code = 1;
};
template <class T = void> using Or = std::expected<T, Stop>;
inline std::unexpected<Stop> stop(std::string text, std::string hint = {}, int code = 1) { return std::unexpected(Stop{std::move(text), std::move(hint), code}); }

class Say {
    std::string text;
    std::array<bool, 3> color{}, watched{};     // by descriptor: 1 and 2
    std::optional<long> set;                    // COLUMNS
    bool any = false, lost = false, passing = false;

    static bool colored(bool terminal) {
        const bool plain = variable("NO_COLOR").has_value();
        if (variable("CLICOLOR_FORCE").value_or("0") != "0" && !plain) return true;
        return !plain && variable("TERM").value_or("") != "dumb" && terminal;
    }
    [[nodiscard]] long columns() const {
        if (set) return *set;
        winsize size{};
        return !::ioctl(1, TIOCGWINSZ, &size) && size.ws_col ? size.ws_col : 100;
    }
    std::vector<std::string> under(std::string_view what, std::size_t fd) const {
        const std::string pad(Screen::pad);
        const long wide = watched.at(fd) ? columns() - static_cast<long>(pad.size()) : 0;
        if (wide >= 20 && columns_in(what) > static_cast<std::size_t>(wide))
            if (auto out = wrap(what, static_cast<std::size_t>(wide)); !out.empty()) {
                for (auto &part : out) part.insert(0, pad);
                return out;
            }
        return {pad + std::string(what)};
    }
    void put(std::size_t fd, const std::string &what) {
        if (fd == 2) flush(), (void)write_all(2, what, "the error");
        else if (text += what; watched[1] && text.ends_with('\n')) flush();        // a person sees each line as it comes
    }
public:
    // Asked before anything is said: what COLUMNS holds may be Python's to read.
    Say() : watched{false, ::isatty(1) != 0, ::isatty(2) != 0} {
        color = {false, colored(watched[1]), colored(watched[2])};
        const std::string said = variable("COLUMNS").value_or("");
        const auto wide = number<long>(said);
        if (!wide && (!is_ascii(said) || std::ranges::any_of(said, is_digit))) hand_over();
        if (wide && *wide > 0) set = *wide;
        for (int s : {SIGPIPE, SIGXFSZ}) std::signal(s, SIG_IGN);       // the write itself says so
    }
    [[nodiscard]] bool terminal() const { return watched[1] && ::isatty(0); }
    [[nodiscard]] bool said_any() const { return any; }

    [[nodiscard]] std::string pale(std::string_view what, std::size_t fd = 1) const { return Screen::ink("37", what, color.at(fd)); }
    [[nodiscard]] std::string dim(std::string_view what, std::size_t fd = 1) const { return Screen::ink("90", what, color.at(fd)); }

    void line(std::string_view what = {}) { put(1, std::string(what) + "\n"); }
    void part(std::string_view what) { put(1, std::string(what)); }
    void error_line(std::string_view what) { put(2, std::string(what) + "\n"); }
    void note(std::string_view what, std::size_t fd = 1) { for (const auto &part : under(what, fd)) put(fd, dim(part, fd) + "\n"); }
    // One line of the log: its state, then what there is to say.
    void log(std::string_view state, std::string_view what, std::size_t fd) {
        auto parts = under(what, fd);
        std::string all = (state == "[  OK  ]" ? std::string(state) : pale(state, fd)) + " " + parts.front().substr(Screen::pad.size()) + "\n";
        for (std::size_t i = 1; i < parts.size(); ++i) all += parts[i] + "\n";
        put(fd, all);
    }
    void done(std::string_view what) { log("[  OK  ]", what, 1); }
    void warn(std::string_view what) { log("[ WARN ]", what, 2); }
    int complain(const Stop &why) {
        log("[FAILED]", why.text, 2);
        for (std::string_view line : lines(why.hint)) if (!line.empty()) note(line, 2);
        return why.code;
    }
    // One line that replaces itself; nothing when nobody watches.
    void progress(std::string_view what) {
        if (!watched[2] || (what.empty() && !passing)) return;
        passing = !what.empty();
        flush();
        (void)write_all(2, "\r\033[K" + (what.empty() ? "" : dim(std::string(Screen::pad) + std::string(what), 2)), "the terminal");
    }
    [[nodiscard]] bool shows_progress() const { return watched[2]; }

    // Rows whose columns line up, the first one to the right.
    void table(const std::vector<std::pair<std::string, std::string>> &rows, std::string_view indent) {
        std::size_t wide = 0;
        for (const auto &[a, b] : rows) wide = std::max(wide, columns_in(a));
        for (const auto &[a, b] : rows) {
            std::string all = std::string(indent) + std::string(wide - columns_in(a), ' ') + a + "  " + b;
            while (all.ends_with(' ')) all.pop_back();
            line(all);
        }
    }

    // False when the reader has gone. Nothing taken at all, and nothing done yet: Python's to explain (hand_over in finish()).
    bool flush() {
        std::string_view rest = text;
        while (!rest.empty() && !lost) {
            const ssize_t n = ::write(1, rest.data(), rest.size());
            if (n < 0 && try_again(1)) continue;
            if (n < 0) { gone = errno; lost = true; break; }
            any = true;
            rest.remove_prefix(static_cast<std::size_t>(n));
        }
        text.clear();
        return !lost;
    }
    // The end of a command. CHANGED: something was done, so it cannot be told again by Python.
    int finish(int code, bool changed) {
        if (flush() || gone == EPIPE) return lost ? 0 : code;
        if (!any && !changed) { for (int s : {SIGPIPE, SIGXFSZ}) std::signal(s, SIG_DFL); hand_over(); }
        return complain(Stop{std::generic_category().message(gone), hint_for(gone), 1});
    }
private:
    int gone = 0;
    // As main() of entropy/__init__.py has them.
    static std::string hint_for(int code) {
        switch (code) {
            case ENOSPC: return "the disk is full: delete something large, or  entropy reverse prune";
            case EDQUOT: return "the disk quota is used up: delete something large";
            case EACCES: return "that is not yours to touch: look at who owns it, or run this with sudo";
            case EROFS: return "that disk is read-only: sudo journalctl -k   says why";
            default: return "entropy doctor   looks for what is wrong";
        }
    }
};

}
