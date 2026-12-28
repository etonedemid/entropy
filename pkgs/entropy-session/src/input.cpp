// Author: etonedemid
// Which input method is on, for the bar, and the key that goes to the next. Fcitx tells nobody when its method or its settings change: its
// settings file and its name on the bus are watched, and the method is asked for twice a second, but only while there is one to switch to
// and somebody reads it.
#include "helper.hpp"
#include "input_choice.hpp"
#include <deque>
#include <entropy/hypr.hpp>

namespace entropy::session {
namespace {

const Where fcitx{"org.fcitx.Fcitx5", "/controller", "org.fcitx.Fcitx.Controller1"};
constexpr std::size_t most_methods = 1000;

class Input : public Helper {
    struct Entry { std::string name, label, language; };
    using Then = std::function<void(std::optional<Methods>)>;
    std::map<std::string, Entry> entries_known;
    std::string pending, last, line;
    std::string group, on;                  // as Fcitx said it last
    bool polling = false, failed = false, present = true, running = false, busy = false;
    std::deque<std::string> orders;         // "" is a reading, "?" a glance, else what the key said
    Slot step, beside, presence;
    int glances = 0;
    bool other = false;
    Source timer, settle;
    std::vector<Source> watches;

    void call(const std::string &method, std::function<Message(Message)> fill, std::function<void(const Reply &)> then) {
        Message made = service.session.call(fcitx, method, false);
        if (fill) made = fill(std::move(made));
        step = service.session.ask(*this, made, ms(1000), std::move(then));
        // Not even sent: as an answer that did not come.
        if (!step) timer = service.loop.after(*this, ms(2000), [this] { lost(); });
    }

    // One reading: the group, its methods, and the one that is on.
    void snapshot(Then then) {
        call("CurrentInputMethodGroup", nullptr, [this, then = std::move(then)](const Reply &answer) {
            if (!answer.error.empty()) return then(std::nullopt);
            group = Reader(answer.m).text();
            call("InputMethodGroupInfo", [this](Message m) { return Message(std::move(m).text(group)); }, [this, then](const Reply &info) {
                if (!info.error.empty()) return then(std::nullopt);
                Methods state;
                Reader r(info.m);
                r.text();
                if (r.into('a', "(ss)")) while (r.into('r', "ss")) {
                    std::string method = r.text();
                    r.text();
                    r.out();
                    if (!state.has(method) && state.methods.size() < most_methods) state.methods.push_back(method);
                }
                call("CurrentInputMethodInfo", nullptr, [this, state, then](const Reply &current) mutable {
                    if (!current.error.empty()) return then(std::nullopt);
                    Reader c(current.m);
                    on = state.current = c.text();
                    state.name = c.text();
                    c.skip("ss");
                    state.label = c.text();
                    state.language = c.text();
                    then(c.fine() ? std::optional(std::move(state)) : std::nullopt);
                });
            });
        });
    }
    // Is it still the same group and method? Both asked at once: this is what is done twice a second.
    void glance() {
        glances = 2;
        other = false;
        auto seen = [this](std::string was) {
            return [this, was = std::move(was)](const Reply &answer) {
                other |= !answer.error.empty() || Reader(answer.m).text() != was;
                if (--glances == 0) other ? refresh() : finish();
            };
        };
        step = service.session.ask(*this, service.session.call(fcitx, "CurrentInputMethodGroup", false), ms(1000), seen(group));
        beside = service.session.ask(*this, service.session.call(fcitx, "CurrentInputMethodInfo", false), ms(1000), seen(on));
        if (!step || !beside) refresh();
    }
    void refresh() {
        beside.reset();
        snapshot([this](std::optional<Methods> state) {
            if (!state) return lost();
            if (!state->has(pending)) pending.clear();
            if (pending.empty() || state->current.empty()) return complete(std::move(*state));
            // Before a program has the keyboard Fcitx has nothing to set: the choice waits until then.
            call("SetCurrentIM", [this](Message m) { return Message(std::move(m).text(pending)); }, [this](const Reply &answer) {
                if (!answer.error.empty()) return lost();
                snapshot([this](std::optional<Methods> now_on) {
                    if (!now_on) return lost();
                    if (now_on->current == pending) pending.clear();
                    complete(std::move(*now_on));
                });
            });
        });
    }
    // Without a program that has the keyboard: what it will be.
    void complete(Methods state) {
        if (!state.current.empty()) { last = state.current; return count(std::move(state)); }
        std::string chosen = !pending.empty() ? pending : state.has(last) ? last : state.methods.empty() ? "" : state.methods.front();
        auto named = [this, chosen](Methods to) {
            if (auto found = entries_known.find(chosen); found != entries_known.end()) { to.current = chosen; to.name = found->second.name; to.label = found->second.label; to.language = found->second.language; }
            count(std::move(to));
        };
        if (entries_known.contains(chosen)) return named(std::move(state));
        call("AvailableInputMethods", nullptr, [this, state, named](const Reply &answer) {
            if (!answer.error.empty()) return lost();
            entries_known.clear();
            Reader r(answer.m);
            if (r.into('a', "(ssssssb)")) while (r.into('r', "ssssssb")) {
                std::string id = r.text();
                Entry e;
                e.name = r.text();
                r.skip("ss");
                e.label = r.text();
                e.language = r.text();
                r.flag();
                r.out();
                if (entries_known.size() < 10 * most_methods) entries_known[id] = std::move(e);
            }
            named(state);
        });
    }
    // With one keyboard in one group nothing can change but the settings, and those are watched.
    void count(Methods state) {
        show(state);
        if (state.methods.size() > 1 || std::ranges::any_of(state.methods, [](const std::string &m) { return !m.starts_with("keyboard-"); })) { polling = true; failed = false; return finish(); }
        call("InputMethodGroups", nullptr, [this](const Reply &answer) {
            failed = !answer.error.empty();
            if (!failed) {
                int groups = 0;
                Reader r(answer.m);
                if (r.into('a', "s")) while (r.more() && groups < 2) { r.text(); ++groups; }
                polling = groups > 1;
            }
            finish();
        });
    }
    void lost() {     // nobody there, or no answer
        failed = true;
        pending.clear();
        last.clear();
        show({});
        finish();
    }
    void show(const Methods &state) {
        std::string text = state.line();
        if (text == line) return;
        line = std::move(text);
        service.tell(*this, line);
    }
    void finish() {
        step.reset();
        beside.reset();
        timer.reset();
        busy = false;
        if (!orders.empty()) return next();
        if (!running) return;
        if (!pending.empty()) timer = service.loop.after(*this, ms(50), [this] { order(""); });
        else if (polling && present) timer = service.loop.after(*this, ms(500), [this] { order("?"); });
        else if (failed && present) timer = service.loop.after(*this, ms(2000), [this] { order(""); });
    }
    void order(const std::string &what) {
        if (orders.size() < 16) orders.push_back(what);
        next();
    }
    void next() {
        if (busy || orders.empty()) return;
        std::string what = std::move(orders.front());
        orders.pop_front();
        busy = true;
        timer.reset();
        if (what.empty()) refresh();
        else if (what == "?") glance();
        else cycle(what == "cycle back" ? -1 : 1);
    }

    bool turn(const std::vector<Board> &boards, std::optional<long> index, long by) {
        for (const Turn &t : turns(boards, index, by)) {
            auto said = hyprland_ask("/switchxkblayout " + t.board + " " + std::to_string(t.index), ms(1000));
            if (!said) return false;
        }
        return true;
    }
    void cycle(long by) {
        auto answer = hyprland_ask("j/devices", ms(1000));
        auto boards = answer ? read_boards(*answer) : std::nullopt;
        if (!boards) { pending.clear(); return refresh(); }
        snapshot([this, by, boards = std::move(*boards)](std::optional<Methods> state) {
            if (!state) { if (!turn(boards, std::nullopt, by)) pending.clear(); return refresh(); }     // without Fcitx the layouts still go round
            std::string current = !pending.empty() ? pending : !state->current.empty() ? state->current : last;
            state->current = state->has(current) ? current : state->methods.empty() ? "" : state->methods.front();
            if (auto choice = next_choice(*state, boards, by)) {
                pending = choice->method;
                if (choice->layout && !turn(boards, choice->layout, by)) pending.clear();
            }
            refresh();
        });
    }

    // A saved file and a restarted Fcitx come as several events; one reading when they are over.
    void changed(ms time = ms(200)) { settle = service.loop.after(*this, time, [this] { order(""); }); }
    void follow_profile() {
        watches.clear();
        std::string own_home = home(), own = environment("FCITX_CONFIG_HOME"), config = environment("XDG_CONFIG_HOME"), cwd = "/";
        if (pid_t pid = service.session.process(fcitx.name); pid > 0) {
            std::string at = "/proc/" + std::to_string(pid), around = text_of(at + "/environ", 4U << 20U);
            if (!around.empty()) {
                own.clear();
                config.clear();
                for (std::string_view rest = around; !rest.empty();) {
                    std::string_view one = rest.substr(0, rest.find('\0'));
                    rest.remove_prefix(std::min(rest.size(), one.size() + 1));
                    if (one.starts_with("HOME=") && one.size() > 5) own_home = one.substr(5);
                    else if (one.starts_with("FCITX_CONFIG_HOME=")) own = one.substr(18);
                    else if (one.starts_with("XDG_CONFIG_HOME=")) config = one.substr(16);
                }
                if (std::string there = link_text(at + "/cwd"); !there.empty()) cwd = there;
            }
        }
        std::string path = profile_path(own_home, own, config, cwd), real = real_path(path);
        watch(path);
        if (!real.empty() && real != path) watch(real);      // a link into somebody's dotfiles is saved at its end
    }
    void watch(const std::string &path) {
        std::string folder(folder_of(path)), name(base_name(path));
        if (is_folder(folder)) {
            watches.push_back(service.loop.changes(*this, folder, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_DELETE_SELF, [this, name](std::uint32_t what, const std::string &which) {
                if (which == name) changed();
                if (what & (IN_DELETE_SELF | IN_IGNORED)) settle = service.loop.after(*this, ms(200), [this] { follow_profile(); order(""); });
            }));
            return;
        }
        // Not made yet: wait for the first folder that is missing.
        while (folder.size() > 1 && !is_folder(folder)) folder = std::string(folder_of(folder));
        watches.push_back(service.loop.changes(*this, folder.empty() ? "/" : folder, IN_CREATE | IN_MOVED_TO, [this](std::uint32_t, const std::string &) { settle = service.loop.after(*this, ms(200), [this] { follow_profile(); order(""); }); }));
    }
    void begin() {
        if (running) return;
        running = true;
        presence = service.session.listen(*this, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" + fcitx.name + "'", [this](sd_bus_message *m) {
            Reader r(m);
            r.text();
            r.text();
            present = !r.text().empty();
            if (present) follow_profile();
            else if (!busy) timer.reset();
            changed(ms(present ? 200 : 1000));      // when it only starts anew, nothing need blink
        });
        present = service.session.process(fcitx.name) > 0;
        follow_profile();
        order("");
    }
    void end() {
        running = false;
        presence.reset();
        watches.clear();
        settle.reset();
        timer.reset();
    }

public:
    using Helper::Helper;
    Result<> start() override {
        if (auto bus = service.need(false); !bus) return bus;
        if (service.alone) begin();
        return {};
    }
    [[nodiscard]] std::string now() override { return line; }
    void heard(const std::string &what) override { if (what == "cycle" || what == "cycle back") order(what); }
    void readers(std::size_t how_many) override { how_many ? begin() : end(); }
};

}
std::unique_ptr<Helper> input(Service &service) { return std::make_unique<Input>(service, names[8], 'i'); }

}
