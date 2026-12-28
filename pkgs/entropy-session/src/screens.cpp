// Author: etonedemid
// The screens: a shut lid beside another screen turns the panel off, an open one brings it back, a screen without a mode is asked again
// until it has one, and logind keeps its hands off the lid while a screen it does not count is in use.
// The waiting is in the service. The work is a short run of its own, `entropy-session do screens`, and says in words what it found.
#include "hardware.hpp"
#include "screens_read.hpp"
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>

namespace entropy::session {
namespace {

std::optional<std::vector<Screen>> ask_screens() {
    auto answer = hyprland_ask("j/monitors all", ms(5000));
    return answer ? read_screens(*answer) : std::nullopt;
}
void reload() { (void)hyprland_ask("/reload", ms(5000)); }

// -- the panel and the lid

class Clamshell {
    std::string flags = state_home() + "/toggles/hypr/", flag = flags + "internal-monitor-clamshell.lua", kept_scale = flags + "internal-monitor-scale";
    std::string inner;
    std::vector<Screen> all;
    MonitorsLua lua{text_of(home() + "/.config/hypr/monitors.lua", 1U << 20U)};

    void look() { all = ask_screens().value_or(std::vector<Screen>()); }
    [[nodiscard]] std::string monitors_state(std::string_view file) const {
        std::string at = environment("XDG_STATE_HOME");
        return text_of((at.empty() ? home() + "/.local/state" : at) + "/entropy/monitors/" + std::string(file), 1U << 20U);
    }
    // The screen itself, whatever plug it is on.
    [[nodiscard]] std::string identity() const {
        std::string known_screens = monitors_state("workspaces"), out;
        for (std::string_view line : lines(known_screens)) if (field(line, 2) == inner) { out = field(line, 3); break; }
        if (out.empty()) for (const Screen &s : all) if (s.name == inner) out = s.description;
        if (out.empty()) out = inner;
        for (char &c : out) if (c == '\t' || c == '\n') c = ' ';
        return out;
    }
    // What was chosen in the screen panel: 1 mode, 2 position, 3 scale. The identity is the last field of the line.
    [[nodiscard]] std::string chosen(std::size_t which) const {
        if (inner.empty() || lua.alone()) return {};
        std::string settings = monitors_state("settings"), who = identity();
        for (std::string_view line : lines(settings)) if (line.substr(line.rfind('\t') + 1) == who) return field(line, which);
        return {};
    }
    [[nodiscard]] std::string set_scale() const {
        std::string scale = chosen(3);
        if (scale.empty() && !inner.empty()) scale = lua.value(inner, "scale");
        if (scale.empty()) scale = lua.value("", "scale");
        return scale.empty() ? lua.local("entropy_monitor_scale") : scale;
    }
    [[nodiscard]] std::string scale_now() const {
        for (const Screen &s : all) if (s.name == inner && !s.off()) return s.scale;
        return {};
    }
    void show(const std::string &scale) const {
        std::string where = chosen(2), mode = chosen(1);
        if (where.empty()) where = lua.value(inner, "position");
        // A panel switched off by hand stays off while there is another screen, plugged in or made up.
        bool other = outer_plugged() || std::ranges::any_of(all, [&](const Screen &s) { return s.name != inner && s.name != "FALLBACK" && s.on(); });
        (void)hyprland_ask("/eval hl.monitor({ output = \"" + inner + "\", " + (other ? "" : "disabled = false, ") + "mode = \"" + (is_mode(mode) ? mode : "preferred") + "\", position = \"" + (is_position(where) ? where : "auto") +
                           "\", scale = " + scale + " })", ms(5000));
    }
    void right_scale() const {
        if (inner.empty()) return;
        std::string set = set_scale(), now = scale_now();
        // "auto" and sums are Hyprland's to resolve: whatever it made of them is right.
        if (is_scale(now) && (!is_scale(set) || lua.alone())) return;
        if (!is_scale(set)) { set = text_of(kept_scale, 64); set = trim(set); }
        if (!is_scale(set)) set = "2";
        if (!same_scale(now, set)) show(set);
    }
    // The scripts bring back a panel that was switched off by hand, or shown on every screen, once it is the only one.
    static void recover(const std::string &file, const std::string &script) {
        if (!is_file(file)) return;
        (void)run({.words = {script, "recover"}, .time = ms(20000)});
    }

public:
    int work() {
        look();
        if (const Screen *found = inner_screen(all)) inner = found->name;
        if (!inner.empty() && !plain_name(inner)) {
            (void)write_all(STDERR_FILENO, "Refusing unsafe internal monitor name\n", "the journal");
            return 1;
        }
        std::string by_hand = flags + "internal-monitor-disable.lua", mirror = flags + "internal-monitor-mirror.lua";
        if (!outer_on(all) && (is_file(by_hand) || is_file(mirror))) {
            recover(by_hand, "entropy-hyprland-monitor-internal");
            recover(mirror, "entropy-hyprland-monitor-internal-mirror");
            look();
        }
        if (lid_shut() && outer_plugged() && outer_on(all)) {
            if (inner.empty() || is_file(by_hand)) return 0;
            if (auto made = make_folders(flags); !made) { log(made.error().text); return 1; }
            if (std::string scale = scale_now(); is_scale(scale)) (void)write_file(kept_scale, scale + "\n");
            auto changed = write_if_new(flag, "hl.monitor({ output = \"" + inner + "\", disabled = true })\n");
            if (!changed) { log(changed.error().text); return 1; }
            if (*changed) reload();
            return 0;
        }
        bool changed = !::unlink(flag.c_str());
        if (changed) { reload(); look(); }
        if (is_file(by_hand) && outer_on(all)) return 0;
        right_scale();
        if (changed && !inner.empty()) (void)hyprland_ask("/dispatch hl.dsp.dpms({ action = \"enable\", monitor = \"" + inner + "\" })", ms(5000));
        return 0;
    }
};

// -- the lid while a screen is in use that logind does not count

enum class Lid { hold, release, keep };

// An answer that does not come changes nothing: letting go would put a shut computer to sleep.
Lid lid_wanted() {
    auto names_out = uncounted();
    if (names_out.empty()) return Lid::release;
    auto all = ask_screens();
    if (!all) return Lid::keep;
    if (std::ranges::none_of(*all, [&](const Screen &s) { return s.on() && std::ranges::find(names_out, s.name) != names_out.end(); }) || !laptop()) return Lid::release;
    auto bus = Bus::open(true);
    if (!bus) return Lid::keep;
    auto answer = bus->ask(get_property(*bus, logind, "HandleLidSwitchDocked"), ms(5000));
    if (!answer) return Lid::keep;
    Reader r = answer->read();
    std::string action = r.into('v', "s") ? r.text() : "";
    return action.empty() ? Lid::keep : action == "ignore" ? Lid::hold : Lid::release;
}

// 0 no screen lacks a mode, 1 one does, 2 Hyprland cannot say.
int modes(const std::optional<std::vector<Screen>> &all) { return !all ? 2 : std::ranges::any_of(*all, [](const Screen &s) { return !s.off() && s.modeless; }) ? 1 : 0; }

// Our own scripts where the switch says so.
int by_script(std::string_view word) {
    const Name &name = *std::ranges::find(names, word, &Name::word);
    auto done = run({.words = old_command(name), .time = ms(60000)});
    return done ? done->code : 2;
}
constexpr std::string_view reload_guard = "/run/entropy/hyprland-reload-guard";

}

int do_clamshell() { return Clamshell().work(); }
int do_modeless() { constexpr std::array<int, 3> codes{1, 0, 2}; return codes.at(static_cast<std::size_t>(modes(ask_screens()))); }

// By its name, for the old watcher and for hands: a unit holds the lid, as the script's did.
int do_lid() {
    const std::string unit = "entropy-lid-inhibit.service";
    Lid wanted = lid_wanted();
    if (wanted == Lid::keep) return 0;
    auto held = run({.words = {"systemctl", "--user", "is-active", "--quiet", unit}});
    bool is_held = held && held->code == 0;
    if (wanted == Lid::release) return is_held ? run({.words = {"systemctl", "--user", "stop", unit}, .time = ms(30000)}).value_or(Answer{1, ""}).code : 0;
    if (is_held) return 0;
    std::vector<std::string> start{"systemd-run", "--user", "--quiet", "--collect", "--unit=" + unit, "--description=Entropy clamshell lid inhibitor", "--property=PartOf=graphical-session.target"};
    // It ends with the unit of whoever keeps it in step. systemd-run takes a backslash away.
    std::string group = text_of(place("ENTROPY_CGROUP_PATH", "/proc/self/cgroup"), 4096);
    group = first_line(group);
    std::string mine(base_name(group));
    if (std::size_t user = group.find("/user@"); user != std::string::npos && group.find(".service/", user) != std::string::npos && (mine.ends_with(".scope") || mine.ends_with(".service"))) {
        replace_all(mine, "\\", "\\\\");
        start.insert(start.end(), {"--property=BindsTo=" + mine, "--property=After=" + mine});
    }
    start.insert(start.end(), {"systemd-inhibit", "--no-ask-password", "--what=handle-lid-switch", "--mode=block", "--who=Entropy", "--why=External display in use", "sleep", "infinity"});
    return run({.words = start, .time = ms(30000), .complain = true}).value_or(Answer{1, ""}).code;
}

// `do screens [set|wait] [modes]`: set the panel and the lid right (wait: also when somebody is at it, once he is done), and reload when a
// screen has no mode. Prints what the watcher needs to know.
int do_screens(std::span<const std::string> what) {
    std::string out;
    auto asked = [&](std::string_view word) { return std::ranges::find(what, word) != what.end(); };
    if (asked("set") || asked("wait")) {
        auto lock = Lock::take(runtime() + "/entropy-monitor-clamshell.lock", Deadline(ms(asked("wait") ? 60000 : 0)));
        if (lock) {
            if (old_wanted("clamshell")) (void)by_script("clamshell");
            else (void)do_clamshell();
            Lid lid = Lid::release;
            if (old_wanted("lid")) (void)by_script("lid");
            else lid = lid_wanted();
            out += lid == Lid::hold ? "lid hold\n" : lid == Lid::release ? "lid release\n" : "";
        } else out += "busy\n";
    }
    auto all = ask_screens();
    if (asked("modes")) {
        int found = old_wanted("modeless") ? std::array<int, 3>{1, 0, 2}.at(static_cast<std::size_t>(std::clamp(by_script("modeless"), 0, 2))) : modes(all);
        bool paused = !entries(std::string(reload_guard)).empty();      // packages change: half of the settings would be read
        if (found == 1 && !paused) reload();
        out += found == 0 ? "modes good\n" : found == 2 ? "modes unknown\n" : paused ? "modes wait\n" : "modes reloaded\n";
    }
    // The lid counts only on a laptop with another screen.
    if (laptop()) out += std::string("lid counts ") + (!all ? "unknown" : outer_on(*all) ? "yes" : "no") + (outer_plugged() ? " plugged\n" : "\n");
    return write_all(STDOUT_FILENO, out, "the service") ? 0 : 1;
}

// After a crash of Hyprland the shell is gone, and nothing locks without it: not a sleep, not the idle time. A Hyprland without the owner's
// settings takes no second lock screen for one that is gone, so it is told to.
int do_shell() {
    if (auto told = hyprland_ask("/eval hl.config({ misc = { allow_session_lock_restore = true } })", ms(10000)); !told) log(told.error().text);
    return run({.words = {"entropy-restart-shell"}, .time = ms(100000), .complain = true}).value_or(Answer{1, ""}).code;
}

// -- the watcher in the service

namespace {

class Screens : public Helper {
    static constexpr std::array<ms, 3> later{ms(1000), ms(4000), ms(11000)};       // a screen needs its time to be all there
    ms backstop{1000LL * seconds_from("ENTROPY_CLAMSHELL_BACKSTOP_SECONDS", 60, 1)};
    Fd events;
    Source reading, again, modes_later, rest;
    std::array<Source, later.size()> repeats;
    Slot changed, woke, owner;
    std::string line;
    Job job;
    bool set = false, set_over = false, look = false;       // what the next run is to do
    bool recovering = false, recover_more = false;
    bool unknown = false;                                   // Hyprland did not say whether another screen is on
    int unanswered = 0, tries = 0;
    ms pause{3000};
    bool held = false;
    Slot asking;

    void begin() {
        if (job.busy() || !(set || set_over || look)) return;
        std::vector<std::string> what{"screens"};
        if (set_over) what.emplace_back("wait");
        else if (set) what.emplace_back("set");
        if (look && recovering) what.emplace_back("modes");
        bool was_set = set || set_over;
        set = set_over = look = false;
        job.start(service.loop, *this, chore(std::move(what), ms(90000)), [this, was_set](int code, const std::string &said) { result(code, said, was_set); begin(); });
    }
    void right(bool now) {
        if (now) { set = true; tries = 0; begin(); }
        for (std::size_t i = 0; i < later.size(); ++i) repeats.at(i) = service.loop.after(*this, later.at(i), [this] { set = true; begin(); });
    }
    void recover() {
        if (recovering) { recover_more = true; return; }
        recovering = look = true;
        unanswered = 0;
        pause = ms(3000);
        begin();
    }
    void result(int code, const std::string &said, bool was_set) {
        if (code != 0) log("the screens could not be looked at (code " + std::to_string(code) + ")");
        std::string modes_said = code == 0 ? "" : "unknown", counts;
        for (std::string_view l : lines(said)) {
            if (l == "lid hold") hold(true);
            else if (l == "lid release") hold(false);
            else if (l == "busy") { if (was_set && ++tries >= 4) set_over = true, tries = 0; }
            else if (l.starts_with("modes ")) modes_said = l.substr(6);
            else if (l.starts_with("lid counts ")) counts = l.substr(11);
        }
        if (code == 0) follow_lid(counts);
        if (recovering && !modes_said.empty()) next_mode(modes_said);
    }
    // Until every screen has a mode: 3 seconds, then twice as long each time, up to a minute.
    void next_mode(const std::string &said) {
        if (said == "good" || (said == "unknown" && ++unanswered > 20)) {
            recovering = false;
            if (std::exchange(recover_more, false) && said == "good") recover();
            return;
        }
        if (said != "unknown") unanswered = 0;
        ms wait = pause;
        if (said == "reloaded") pause = std::min(pause * 2, ms(60000));
        recover_more = false;
        modes_later = service.loop.after(*this, wait, [this] { look = true; begin(); });
    }

    // logind is asked to say when the lid moves, only while that can matter. An answer that did not come: later again.
    void follow_lid(const std::string &counts) {
        bool was_unknown = std::exchange(unknown, counts.starts_with("unknown"));
        if (unknown) {
            if (counts.ends_with("plugged")) watch_lid(true);
            again = service.loop.after(*this, backstop, [this] { look = true; begin(); });
            return;
        }
        again.reset();
        bool on = counts.starts_with("yes");
        watch_lid(on);
        if (was_unknown) right(!on);
    }
    void watch_lid(bool on) {
        if (on == static_cast<bool>(changed)) return;
        if (!on) { changed.reset(); woke.reset(); owner.reset(); rest.reset(); return; }
        if (auto bus = service.need(true); !bus) return log(bus.error().text);
        std::string from = "type='signal',sender='" + logind.name + "',path='" + logind.path + "',";
        changed = service.system.listen(*this, from + "interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'", [this](sd_bus_message *m) {
            Reader r(m);
            r.text();
            bool ours = false;
            r.entries([&](const std::string &key, const std::string &, Reader &) { ours |= key == "LidClosed"; });
            if (r.into('a', "s")) while (r.more()) ours |= r.text() == "LidClosed";
            if (ours) moved();
        });
        woke = service.system.listen(*this, from + "interface='" + logind.interface + "',member='PrepareForSleep'", [this](sd_bus_message *m) { if (!Reader(m).flag()) moved(); });
        owner = service.system.listen(*this, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" + logind.name + "'", [this](sd_bus_message *m) {
            Reader r(m);
            r.text();
            r.text();
            if (!r.text().empty()) moved();
        });
        wait_long();
    }
    void moved() { right(false); wait_long(); }
    // Not every logind tells of the lid: beside another screen we look once a minute.
    void wait_long() { rest = service.loop.after(*this, backstop, [this] { set = true; begin(); wait_long(); }); }

    void hold(bool wanted) {
        if (wanted == held || asking) return;
        if (!wanted) { held = false; service.keep("lid", nullptr); return; }
        if (auto bus = service.need(true); !bus) return log(bus.error().text);
        asking = service.system.ask(*this, inhibit(service.system, "handle-lid-switch", "External display in use", "block"), ms(5000), [this](const Reply &answer) {
            asking.reset();
            Fd fd = answer.error.empty() ? descriptor(answer.m) : Fd();
            if (!fd) return log("the lid could not be held: " + answer.error);
            held = true;
            service.keep("lid", &fd);
        });
    }

    void event(std::string_view said) {
        std::string_view kind = said.substr(0, said.find(">>"));
        if (kind == "monitoradded" || kind == "monitoraddedv2" || kind == "monitorremoved" || kind == "monitorremovedv2") { right(true); recover(); }
        else if (kind == "configreloaded") { recover(); if (unknown) { look = true; begin(); } }
    }
    void read() {
        std::array<char, 1U << 13U> buffer;
        ssize_t got = ::recv(events.get(), buffer.data(), buffer.size(), MSG_DONTWAIT);
        if (got < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (got <= 0) return gone();
        std::string_view rest_of(buffer.data(), static_cast<std::size_t>(got));
        for (std::size_t end; (end = rest_of.find('\n')) != std::string_view::npos; rest_of.remove_prefix(end + 1)) {
            if (line.size() + end < 65536) event(line.append(rest_of.substr(0, end)));
            line.clear();
        }
        line.append(rest_of.substr(0, 65536));
        if (line.size() > 65536) line.assign(65536, '?');      // no event of ours: the rest of it is passed over
    }
    void gone() {
        reading.reset();
        events.reset();
        if (service.alone) return service.loop.end(0);      // as the script: it ends with Hyprland
        log("Hyprland has gone");
        service.hyprland_ended();
    }

public:
    using Helper::Helper;
    Result<> start() override {
        if (Fd was = service.kept("lid")) { held = true; service.keep("lid", &was); }
        std::string folder = hyprland_folder();
        if (folder.empty()) return fail("not inside a Hyprland session");
        auto made = connect_unix(folder + "/.socket2.sock", Deadline(ms(2000)));
        if (!made) return std::unexpected(std::move(made.error()));
        events = std::move(*made);
        reading = service.loop.when(*this, events.get(), EPOLLIN, [this](std::uint32_t) { read(); });
        right(true);
        recover();
        return {};
    }
};

}
std::unique_ptr<Helper> screens(Service &service) { return std::make_unique<Screens>(service, names[0], 'w'); }

}
