// Author: etonedemid
// What the updater reads and what its window gets. Reports, lists and log lines hold words from outside: package names, versions,
// what a program printed. All of it passes here once, and comes out as plain text of a known length and numbers in range, so
// that the window's file always has the shape docs/updater.md promises.
#pragma once
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace updater {
using namespace entropy;

inline constexpr std::array<std::string_view, 8> step_names{"look", "mark", "keys", "download", "install", "images", "finish", "aur"};
inline constexpr std::size_t roots_steps = 6;           // the first of them are root's
inline constexpr std::size_t most_packages = 10000, most_names = 1000, most_lines = 12, most_others = 20;
inline constexpr std::string_view root_log = "/var/log/entropy-update.log", roots_log = "log";      // the second: its entry in after.trouble

// -- text
// Letters that show nothing and turn the rest of a line around, or end it.
constexpr bool misleading(long p) {
    return p < 0x20 || (p >= 0x7f && p < 0xa0) || (p >= 0x200b && p <= 0x200f) || (p >= 0x2028 && p <= 0x202e) || (p >= 0x2060 && p <= 0x206f) || p == 0xfeff ||
           (p >= 0xd800 && p < 0xe000) || (p >= 0xfff0 && p < 0xfffc);
}
// Behind an escape at AT: where the sequence is over.
inline std::size_t behind_escape(std::string_view s, std::size_t at) {
    if (++at >= s.size()) return at;
    const char kind = s.at(at++);
    if (kind == '[') {
        while (at < s.size() && (s.at(at) < 0x40 || s.at(at) > 0x7e) && s.at(at) >= 0x20) ++at;
        return std::min(at + 1, s.size());
    }
    if (kind == ']' || kind == 'P' || kind == '_' || kind == '^' || kind == 'X') {      // up to a bell or ESC backslash
        for (; at < s.size() && s.at(at) != '\n'; ++at) {
            if (s.at(at) == '\a') return at + 1;
            if (s.at(at) == '\x1b') return std::min(at + 2, s.size());
        }
        return at;
    }
    while (at < s.size() && kind >= 0x20 && kind < 0x30 && s.at(at) >= 0x20 && s.at(at) < 0x30) ++at;
    return kind >= 0x20 && kind < 0x30 ? std::min(at + 1, s.size()) : at;
}
// At most MOST letters without anything a terminal or a text view would act on. Bytes that are no letter become a mark.
inline std::string plain(std::string_view s, std::size_t most = 200) {
    std::string out;
    std::size_t letters = 0;
    for (std::size_t at = 0; at < s.size() && letters < most;) {
        if (s.at(at) == '\x1b') { at = behind_escape(s, at); continue; }
        if (s.at(at) == '\t' || s.at(at) == '\n') { out += ' '; ++letters; ++at; continue; }
        long p = utf8_next(s, at);
        if (p < 0) p = 0xfffd;
        if (misleading(p)) continue;
        utf8_put(out, p);
        ++letters;
    }
    return std::string(trim(std::string_view(out)));
}
// The last lines of a log, from the piece at its end. CUT: the piece begins inside a line. A line written over itself (a meter)
// counts as it looked last.
inline std::vector<std::string> last_lines(std::string_view piece, bool cut) {
    if (cut) piece.remove_prefix(std::min(piece.size(), piece.find('\n') == std::string_view::npos ? 0 : piece.find('\n') + 1));
    std::vector<std::string> out;
    const auto all = lines(piece);
    for (auto line = all.rbegin(); line != all.rend() && out.size() < most_lines; ++line) {
        std::string_view last = *line;
        while (last.ends_with('\r')) last.remove_suffix(1);
        last.remove_prefix(last.rfind('\r') + 1);       // npos + 1 is 0
        if (std::string text = plain(last); !text.empty()) out.push_back(std::move(text));
    }
    std::ranges::reverse(out);
    return out;
}

// -- values: whatever is there, what comes out has the right type
inline std::string text_in(const Json &in, std::string_view key, std::size_t most = 200) { return in[key].is_string() ? plain(in[key].text, most) : std::string(); }
inline std::string word_in(const Json &in, std::string_view key, std::initializer_list<std::string_view> known) {
    for (std::string_view k : known) if (in[key].is_string() && in[key].text == k) return std::string(k);
    return {};
}
inline long number_in(const Json &in, std::string_view key) { return std::clamp(in[key].type == Json::Number ? in[key].integer() : 0L, 0L, 1L << 53); }
inline bool flag_in(const Json &in, std::string_view key) { return in[key].type == Json::Bool && in[key].flag; }
template <class T, class F> std::vector<T> list_in(const Json &in, std::string_view key, std::size_t most, F &&each) {
    std::vector<T> out;
    if (const Json &found = in[key]; found.type == Json::Array)
        for (const Json &item : found.items) if (out.size() < most) if (std::optional<T> made = each(item)) out.push_back(*std::move(made));
    return out;
}
inline std::vector<std::string> texts_in(const Json &in, std::string_view key, std::size_t most, std::size_t letters = 400) {
    return list_in<std::string>(in, key, most, [&](const Json &item) -> std::optional<std::string> {
        std::string text = item.is_string() ? plain(item.text, letters) : std::string();
        return text.empty() ? std::nullopt : std::optional(std::move(text));
    });
}
inline Json texts(const std::vector<std::string> &from) {
    Json out = Json::array();
    for (const auto &t : from) out.push(t);
    return out;
}

struct Package {
    std::string name, from, to, repository, group;
    long bytes = 0;
    static std::optional<Package> of(const Json &in) {
        Package p{text_in(in, "name", 100), text_in(in, "from", 100), text_in(in, "to", 100), text_in(in, "repository", 60), word_in(in, "group", {"entropy", "restart", "login"}), number_in(in, "bytes")};
        if (p.group.empty()) p.group = "program";
        return p.name.empty() ? std::nullopt : std::optional(std::move(p));
    }
    [[nodiscard]] Json json(bool all) const {
        Json out = Json::object();
        out.set("name", name), out.set("from", from), out.set("to", to);
        if (all) out.set("repository", repository), out.set("bytes", bytes), out.set("group", group);
        return out;
    }
};
struct Step {
    std::string state = "waiting", unit, now;
    long at = 0, of = 0;
};
struct Wrong {
    std::string text, hint, step;
    static std::optional<Wrong> of(const Json &in) {
        Wrong w{text_in(in, "text", 400), text_in(in, "hint", 400), text_in(in, "step", 20)};
        return w.text.empty() ? std::nullopt : std::optional(std::move(w));
    }
    [[nodiscard]] Json json() const {
        Json out = Json::object();
        out.set("text", text), out.set("hint", hint), out.set("step", step);
        return out;
    }
};
struct Trouble {
    std::string id, text, command;
    static std::optional<Trouble> of(const Json &in) {
        Trouble t{text_in(in, "id", 200), text_in(in, "text", 400), text_in(in, "command", 1000)};
        return t.id.empty() ? std::nullopt : std::optional(std::move(t));
    }
};
struct After {
    std::vector<std::string> restart, login, settings;
    std::vector<Trouble> trouble;
    static std::vector<Trouble> trouble_in(const Json &in) { return list_in<Trouble>(in, "trouble", 100, Trouble::of); }
    static std::optional<After> of(const Json &in) {
        if (!in["after"].is_object()) return std::nullopt;
        const Json &a = in["after"];
        return After{texts_in(a, "restart", most_names), texts_in(a, "login", most_names), texts_in(a, "settings", most_names, 1000), trouble_in(a)};
    }
};
// Of the steps in IN, by name; NONE where it does not speak of one.
inline std::array<std::optional<Step>, step_names.size()> steps_in(const Json &in) {
    std::array<std::optional<Step>, step_names.size()> out;
    if (in["steps"].type != Json::Array) return out;
    for (const Json &item : in["steps"].items)
        for (std::size_t i = 0; i < step_names.size(); ++i)
            if (item["id"].is_string() && item["id"].text == step_names.at(i)) {
                Step s{word_in(item, "state", {"waiting", "busy", "ok", "failed", "skipped"}), word_in(item, "unit", {"bytes", "packages"}), text_in(item, "now", 100), number_in(item, "at"), number_in(item, "of")};
                if (s.state.empty()) s.state = "waiting";
                s.at = std::min(s.at, s.of);
                out.at(i) = std::move(s);
            }
    return out;
}

// -- a report of report.py: root's part or the person's
struct Part {
    std::string run, run_of, only, by, state, checkpoint;
    long pid = 0, born = 0, person = 0, started = 0, ended = 0, tries = 1;
    bool stoppable = false;
    std::array<std::optional<Step>, step_names.size()> steps;
    std::vector<Package> packages;
    std::optional<Wrong> error;
    std::optional<After> after;
    std::vector<Trouble> trouble;
    [[nodiscard]] bool running() const { return state == "running"; }

    static std::optional<Part> of(std::string_view text) {
        auto in = Json::parse(text);
        if (!in || !in->is_object()) return std::nullopt;
        Part p;
        p.run = text_in(*in, "run", 80), p.run_of = text_in(*in, "run_of", 80), p.only = text_in(*in, "only"), p.by = word_in(*in, "by", {"window", "terminal"});
        p.state = word_in(*in, "state", {"running", "done", "failed", "stopped"});
        if (p.run.empty() || p.state.empty()) return std::nullopt;
        p.checkpoint = text_in(*in, "checkpoint", 40), p.pid = number_in(*in, "pid"), p.born = number_in(*in, "born"), p.person = number_in(*in, "person");
        p.started = number_in(*in, "started"), p.ended = number_in(*in, "ended"), p.tries = std::max(1L, number_in(*in, "tries"));
        p.stoppable = flag_in(*in, "stoppable"), p.steps = steps_in(*in), p.packages = list_in<Package>(*in, "packages", most_packages, Package::of);
        p.error = Wrong::of((*in)["error"]), p.after = After::of(*in), p.trouble = After::trouble_in(*in);
        return p;
    }
};

// -- the window's file
struct Shown {
    std::string state = "none", log{root_log}, checkpoint;
    long checked = 0, started = 0, ended = 0;
    std::vector<Package> packages, aur;
    std::vector<std::string> others;            // programs built here whose name is another one's in the AUR
    std::vector<Step> steps;                    // none, or all of step_names
    std::vector<std::string> tail;
    bool stoppable = false, unreached = false;  // unreached: Entropy's releases did not answer the last look
    std::optional<Wrong> error;
    std::optional<After> after;
    // For the updater itself, when it has to go on where another one of it ended: root's run that is shown, the one before it, and what
    // it was at. The window does not look at these.
    std::string run, before, job;

    [[nodiscard]] bool busy() const { return state == "running" || state == "asking"; }

    static Shown of(std::string_view text) {
        Shown s;
        auto in = Json::parse(text);
        if (!in || !in->is_object()) return s;
        s.state = word_in(*in, "state", {"looking", "ready", "asking", "running", "done", "failed", "stopped"});
        if (s.state.empty()) s.state = "none";
        if (std::string log = text_in(*in, "log", 1000); log.starts_with('/')) s.log = log;
        s.checkpoint = text_in(*in, "checkpoint", 40), s.checked = number_in(*in, "checked"), s.started = number_in(*in, "started"), s.ended = number_in(*in, "ended");
        s.packages = list_in<Package>(*in, "packages", most_packages, Package::of), s.aur = list_in<Package>(*in, "aur", most_packages, Package::of), s.others = texts_in(*in, "others", most_others, 100);
        s.unreached = flag_in(*in, "unreached");
        if (auto found = steps_in(*in); std::ranges::any_of(found, [](const auto &f) { return f.has_value(); }))
            for (auto &f : found) s.steps.push_back(f.value_or(Step{}));
        s.tail = texts_in(*in, "tail", most_lines, 200), s.stoppable = flag_in(*in, "stoppable"), s.error = Wrong::of((*in)["error"]), s.after = After::of(*in);
        s.run = text_in(*in, "run", 80), s.before = text_in(*in, "before", 80), s.job = text_in(*in, "job", 20);
        return s;
    }

    [[nodiscard]] std::string text() const {
        Json out = Json::object();
        out.set("version", 1), out.set("state", state), out.set("checked", checked), out.set("started", started), out.set("ended", ended);
        Json list = Json::array(), foreign = Json::array(), stairs = Json::array();
        long bytes = 0;
        for (const auto &p : packages) list.push(p.json(true)), bytes = std::min(bytes + p.bytes, 1L << 53);
        for (const auto &p : aur) foreign.push(p.json(false));
        for (std::size_t i = 0; i < steps.size() && i < step_names.size(); ++i) {
            const Step &s = steps.at(i);
            Json one = Json::object();
            one.set("id", std::string(step_names.at(i))), one.set("state", s.state), one.set("at", s.at), one.set("of", s.of), one.set("unit", s.unit), one.set("now", s.now);
            stairs.push(std::move(one));
        }
        out.set("packages", std::move(list)), out.set("bytes", bytes), out.set("aur", std::move(foreign)), out.set("others", texts(others)), out.set("unreached", unreached);
        out.set("steps", std::move(stairs)), out.set("tail", texts(tail)), out.set("log", log), out.set("stoppable", stoppable), out.set("checkpoint", checkpoint);
        out.set("error", error ? error->json() : Json());
        Json then;
        if (after) {
            then.set("restart", texts(after->restart)), then.set("login", texts(after->login)), then.set("settings", texts(after->settings));
            Json all = Json::array();
            for (const auto &t : after->trouble) {
                Json one = Json::object();
                one.set("id", t.id), one.set("text", t.text), one.set("command", t.command);
                all.push(std::move(one));
            }
            then.set("trouble", std::move(all));
        }
        out.set("after", std::move(then)), out.set("run", run), out.set("before", before), out.set("job", job);
        return out.dump(false, true) + '\n';
    }

    // -- how it changes
    void clear_end() { steps.clear(), tail.clear(), error.reset(), after.reset(), checkpoint.clear(), started = ended = 0, stoppable = false, job.clear(), log = root_log; }
    void rest() { clear_end(), state = checked || !packages.empty() || !aur.empty() ? "ready" : "none"; }
    Step &step(std::string_view name) {
        steps.resize(step_names.size());
        return steps.at(static_cast<std::size_t>(std::ranges::find(step_names, name) - step_names.begin()) % step_names.size());
    }
    // The steps REPORT speaks of, FIRST up to LAST.
    void take_steps(const Part &report, std::size_t first, std::size_t last) {
        steps.resize(step_names.size());
        for (std::size_t i = first; i < last; ++i) if (const auto &s = report.steps.at(i)) steps.at(i) = *s;
    }
    void take_root(const Part &r) {
        take_steps(r, 0, roots_steps), run = r.run, checkpoint = r.checkpoint, started = r.started, stoppable = r.stoppable;
        if (!r.packages.empty()) packages = r.packages;
    }
};

// What `entropy-py update look` found: false when it is nothing to read, or said why it could not.
struct Found {
    std::vector<Package> packages, aur;
    std::vector<std::string> others;
    std::optional<Wrong> error;
    bool unreached = false;
    static std::optional<Found> of(std::string_view text) {
        auto in = Json::parse(text);
        if (!in || !in->is_object()) return std::nullopt;
        Found f{list_in<Package>(*in, "packages", most_packages, Package::of), list_in<Package>(*in, "aur", most_packages, Package::of), texts_in(*in, "others", most_others, 100), Wrong::of((*in)["error"]), flag_in(*in, "unreached")};
        if (f.error) f.error->step = "look";
        return f;
    }
};

}
