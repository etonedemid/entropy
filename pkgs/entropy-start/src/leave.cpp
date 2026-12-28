// Author: etonedemid
// entropy-system: turning off, restarting and logging out. A program with unsaved work asks about it when its window is to close, and
// that is waited for. After that nothing holds the computer up: every step has its time.
#include "leave.hpp"
#include "bus.hpp"
#include "pass.hpp"
#include "program.hpp"
#include "start.hpp"
#include <entropy/lock.hpp>
#include <entropy/shell.hpp>

using namespace entropy;
using namespace std::chrono_literals;

namespace start {
namespace {

constexpr std::string_view usage = "Usage: entropy-system <logout|reboot|firmware|shutdown>";

struct Way {
    std::string_view name, anyway, doing, failed, retry;    // the button, and the words of the language files
    std::array<std::string_view, 4> command;
    bool off;
};
constexpr auto ways = std::to_array<Way>({
    {"logout", "Log out anyway", "system.loggingOut", "system.logoutFailed", "system.logoutRetry", {"uwsm", "stop"}, false},
    {"reboot", "Restart anyway", "system.rebooting", "system.rebootFailed", "system.rebootRetry", {"systemctl", "reboot", "--no-wall"}, true},
    {"firmware", "Restart anyway", "system.rebootingToFirmware", "system.firmwareFailed", "system.firmwareRetry", {"systemctl", "reboot", "--firmware-setup", "--no-wall"}, true},
    {"shutdown", "Turn off anyway", "system.shuttingDown", "system.shutdownFailed", "system.shutdownRetry", {"systemctl", "poweroff", "--no-wall"}, true},
});

std::string phrase(std::string_view key) { return said_by({"entropy-i18n", std::string(key)}).value_or(std::string()); }

void say_failed(const Way &way, const std::string &why) {
    const std::string body = why.empty() ? phrase(way.retry) : why;
    (void)finish({"entropy-notification-send", "-u", "critical", phrase(way.failed), body}, 5s);
}

constexpr std::string_view login_name = "org.freedesktop.login1", login_path = "/org/freedesktop/login1", manager = "org.freedesktop.login1.Manager";

// Who keeps the computer from going off, "" for nobody: a program that writes to the disk's first blocks, an update. systemctl says no
// to us then, or asks for a password, and says so only when the windows are gone already.
std::string holder() {
    const Deadline soon(2s);
    auto bus = Bus::open(Bus::of_system(), soon);
    if (!bus) return {};
    auto what = property(*bus, std::string(login_name), std::string(login_path), std::string(manager), "BlockInhibited", soon);
    if (!what || !std::ranges::contains(split(*what, ':'), "shutdown")) return {};
    auto said = bus->call({.to = std::string(login_name), .path = std::string(login_path), .interface = std::string(manager), .member = "ListInhibitors"}, soon);
    if (!said) return {};
    Unpacker in(said->body);
    const auto size = in.number();
    if (!size || !in.align(8)) return {};
    const std::size_t end = in.place() + *size;
    while (in.place() < end && in.align(8)) {
        std::array<std::string, 4> words;       // what, who, why, how
        for (auto &word : words) {
            auto text = in.text();
            if (!text) return {};
            word = *text;
        }
        if (!in.number() || !in.number()) return {};
        if (words[3] == "block" && std::ranges::contains(split(words[0], ':'), "shutdown")) return words[1].empty() ? words[2] : words[2].empty() ? words[1] : words[1] + ": " + words[2];
    }
    return {};
}

bool firmware_can() {
    const Deadline soon(5s);
    auto bus = Bus::open(Bus::of_system(), soon);
    if (!bus) return false;
    auto said = bus->call({.to = std::string(login_name), .path = std::string(login_path), .interface = std::string(manager), .member = "CanRebootToFirmwareSetup"}, soon);
    if (!said) return false;
    Unpacker in(said->body);
    return in.text() == "yes";
}

// While the computer goes off, a lid that closes does not put it to sleep. As long as the file is open.
Fd stay_awake() {
    const Deadline soon(2s);
    auto bus = Bus::open(Bus::of_system(), soon);
    if (!bus) return {};
    Packer body;
    for (std::string_view word : {"sleep:idle:handle-lid-switch", "Entropy", "Shutdown in progress", "block"}) body.text(word);
    auto said = bus->call({.to = std::string(login_name), .path = std::string(login_path), .interface = std::string(manager), .member = "Inhibit", .signature = "ssss", .body = body.all()}, soon);
    return said ? std::move(said->file) : Fd();
}

// A notice with buttons, and what the person did with it.
class Notice {
    std::optional<Bus> bus;
    std::uint32_t number = 0;
    static constexpr std::string_view name = "org.freedesktop.Notifications", path = "/org/freedesktop/Notifications";
public:
    enum class Said : unsigned char { nothing, go, stay };
    Notice(const std::string &title, const std::string &text, std::string_view go) {
        const Deadline soon(3s);
        auto line = Bus::open(Bus::of_user(), soon);
        if (!line || !line->hear("type='signal',sender='org.freedesktop.Notifications',interface='org.freedesktop.Notifications',path='/org/freedesktop/Notifications'", soon)) return;
        Packer body;
        body.text("Entropy"), body.number(0), body.text(""), body.text(title), body.text(sound(text));      // a bus hangs up on what is no UTF-8
        body.list(4, [&] { for (std::string_view word : {std::string_view("go"), go, std::string_view("stay"), std::string_view("Stay")}) body.text(word); });
        body.list(8, [&] {
            body.align(8), body.text("image-path"), body.signature("s"), body.text("entropy");
            body.align(8), body.text("urgency"), body.signature("y"), body.byte(2);
            body.align(8), body.text("transient"), body.signature("b"), body.number(1);
        });
        body.number(0xffffffffU);       // -1: as long as the shell likes
        auto said = line->call({.to = std::string(name), .path = std::string(path), .interface = std::string(name), .member = "Notify", .signature = "susssasa{sv}i", .body = body.all()}, soon);
        if (!said) { journal("entropy-start", "The question about open windows cannot be shown: " + said.error().text); return; }
        Unpacker in(said->body);
        number = in.number().value_or(0);
        if (number) bus = std::move(*line);
    }
    explicit operator bool() const { return bus.has_value(); }
    // Waits for it until SOON at the longest.
    Said wait(const Deadline &soon) {
        while (bus) {
            auto said = bus->next(soon);
            if (!said) {
                if (!soon.over()) bus.reset();      // the bus is gone, not only silent
                break;
            }
            if (said->interface != name) continue;
            Unpacker in(said->body);
            if (in.number() != number) continue;
            if (said->member == "ActionInvoked") return in.text() == "go" ? Said::go : Said::stay;
            if (said->member == "NotificationClosed") { number = 0; return Said::stay; }
        }
        return Said::nothing;
    }
    void close() {
        if (!bus || !number) return;
        Packer body;
        body.number(number);
        (void)bus->call({.to = std::string(name), .path = std::string(path), .interface = std::string(name), .member = "CloseNotification", .signature = "u", .body = body.all()}, Deadline(1s));
        number = 0;
    }
};

// What the programs behind these windows are called, as in the start menu.
std::string program_names(const std::vector<Window> &all) {
    std::vector<std::string> folders = split(or_else("XDG_DATA_HOME", in_home(".local/share")) + ":" + environment("XDG_DATA_DIRS"), ':'), names;
    folders.emplace_back("/usr/share");
    std::erase(folders, "");
    std::set<std::string> seen;
    for (const auto &window : all) {
        if (!counts(window) || !seen.insert(window.name).second) continue;
        std::string entry;
        for (const auto &folder : folders) {
            const std::string place = folder + "/applications/";
            if (!window.name.contains('/')) entry = text_of(place + window.name + ".desktop", text_limit);
            if (entry.empty() && !window.name.empty())
                for (const auto &file : names_in(folder + "/applications")) {
                    if (!file.ends_with(".desktop")) continue;
                    std::string text = text_of(place + file, text_limit);
                    if (std::ranges::contains(lines(text), "StartupWMClass=" + window.name)) { entry = std::move(text); break; }
                }
            if (!entry.empty()) break;
        }
        std::string name = window.name.substr(window.name.rfind('.') + 1);
        for (std::string_view line : lines(entry))
            if (line.starts_with("Name=")) { name = line.substr(5); break; }
        if (name.empty()) name = window.title;
        if (constexpr std::size_t most = 80; name.size() > most) name = name.substr(0, name.rfind(' ', most)).substr(0, most) + "...";
        if (!name.empty()) names.push_back(std::move(name));
    }
    sort_names(names);
    names.erase(std::ranges::unique(names).begin(), names.end());
    std::string out;
    for (const auto &name : names) (out += out.empty() ? "" : ", ") += name;
    return out;
}

// One of us at a time. A new wish while the old one still asks takes its place: the old one looks for the file and gives up.
class Turn {
    std::string file, wish;
    std::optional<Lock> held;
public:
    Turn() : file(session_folder() + "/entropy-leave.lock"), wish(session_folder() + "/entropy-leave.next") {}
    bool take() {
        auto now = Lock::take(file, Deadline(0ms));
        if (!now && !is_file(file)) return true;       // no folder for it: better without than not at all
        if (!now) {
            (void)write_file(wish, "");
            now = Lock::take(file, Deadline(4s));
        }
        ::unlink(wish.c_str());
        if (!now) return false;
        held = std::move(*now);
        return true;
    }
    [[nodiscard]] bool over() const { return held && exists(wish); }
};

// Keeps hold of PROCESS, once, when it is one of this user's.
void remember(std::vector<Program> &programs, long process) {
    if (process < 2 || process > INT_MAX || std::ranges::contains(programs, static_cast<pid_t>(process), &Program::number)) return;
    if (auto owner = status("/proc/" + std::to_string(process)); owner && owner->st_uid == ::geteuid()) programs.emplace_back(static_cast<pid_t>(process), false);
}

enum class Closed : unsigned char { yes, stay, silent };

// Yes when every window is gone or the person says to go on without them. "Stay" when they said so, or answered a program's question
// with "cancel", or opened something new, or left the question alone for a minute.
// PROGRAMS becomes those that had a window: one whose window is gone may still write down what was in it.
Closed windows_closed(const Way &way, const Turn &turn, std::vector<Program> &programs) {
    std::vector<Window> last;
    auto now = [&]() -> std::optional<Question::Open> {
        auto found = windows(1000ms);
        if (found.answer == Windows::Answer::gone) return Question::Open();
        if (found.answer == Windows::Answer::there) last = std::move(found.all);
        for (const auto &window : last)
            if (counts(window)) remember(programs, window.process);
        return found.answer == Windows::Answer::there ? std::optional(Question::of(last)) : std::nullopt;
    };
    std::optional<Question::Open> open;
    for (int i = 0; i < 5 && !open; ++i) open = now();
    if (!open) { journal("entropy-start", "Hyprland does not say which windows are open: nothing is turned off."); return Closed::silent; }
    if (open->empty()) return Closed::yes;
    // Nothing is open, and nothing comes: a program may take its window away first and then ask in another one.
    auto for_good = [&] {
        for (const Deadline soon(300ms); !soon.over() && !all_ended(programs, Deadline(0ms)); std::this_thread::sleep_for(50ms))
            if (auto left = now(); left && !left->empty()) { open = std::move(left); return false; }
        return true;
    };
    std::string all;
    for (const auto &window : *open) all += (all.empty() ? "" : ";") + ("dispatch hl.dsp.window.close({ window = \"address:" + window.second) + "\" })";
    (void)hyprland_ask("[[BATCH]]" + all, 2000ms);
    for (int i = 0; i < 30; ++i) {
        if (auto left = now()) {
            open = std::move(left);
            if (open->empty() && for_good()) return Closed::yes;
        }
        std::this_thread::sleep_for(50ms);
    }

    // The menu that this was chosen in would lie over the question.
    const Fd answer = Shell().send({"shell", "hideAll"});
    if (auto left = now()) open = std::move(left);
    if (open->empty() && for_good()) return Closed::yes;
    Question question(*open);
    Notice notice("Still open", program_names(last), way.anyway);
    for (;;) {
        // Without a notice the programs' own questions are still there to be answered.
        const Deadline next(100ms);
        const auto said = notice ? notice.wait(next) : Notice::Said::nothing;
        const auto left = now();
        const auto told = question.look(left);
        if (told == Question::Answer::closed && said != Notice::Said::go && !for_good()) { question = Question(*open); continue; }
        if (told == Question::Answer::closed || said == Notice::Said::go) { notice.close(); return Closed::yes; }
        if (told == Question::Answer::stay || said == Notice::Said::stay || turn.over()) { notice.close(); return Closed::stay; }
        if (!notice) std::this_thread::sleep_for(ms(next.left()));
    }
}

// "Restart required" and the like: it happens now.
void clear_marks() {
    const std::string folder = state("");
    for (const auto &entry : entries(folder))
        if (entry.type == DT_REG && entry.name.starts_with("re") && entry.name.ends_with("-required") && entry.name.size() >= 11) ::unlink((folder + entry.name).c_str());
}

// 0, or why not: the code of what could not be done, with WHY for the person.
int go(const Way &way, std::string &why) {
    Turn turn;
    if (!turn.take()) { note("entropy-system: already on it"); return 0; }
    // What would say no after the programs are gone is asked before.
    if (way.off && !(why = holder()).empty()) return 1;
    if (way.name == "firmware" && !firmware_can()) return 1;
    std::vector<Program> programs;
    if (auto closed = windows_closed(way, turn, programs); closed != Closed::yes) return closed == Closed::stay ? 0 : 1;

    Shell shell;
    bool covered = false, told = false, perhaps = false;        // PERHAPS: the shell did not say in time whether the cover is there
    Deadline cover(0ms);
    const Deadline word(2s);
    if (way.off) {
        clear_marks();
        const auto said = shell.call({"shell", "showShutdownCover"}, 1500ms);
        const auto time = said ? number<int>(*said) : std::nullopt;
        covered = time.has_value(), perhaps = !said;
        if (time && *time > 0) cover = Deadline(ms(std::min(*time, 5000) + 100));
    }
    // A word about what goes on, where no cover says it, once it takes long enough to wonder.
    auto tell = [&] {
        if (covered || told || !word.over()) return;
        told = true;
        (void)finish({"entropy-osd", "-i", std::string(way.name == "firmware" ? "reboot" : way.name), "-m", phrase(way.doing), "-d", "0"}, 3s, true);
    };
    // What the person let go of, and what opened meanwhile, is asked again. Then two seconds for the programs to end.
    if (auto left = windows(1000ms); !left.all.empty()) {
        std::string all;
        for (const auto &window : left.all) {
            remember(programs, window.process);
            all += (all.empty() ? "" : " ; ") + ("dispatch hl.dsp.window.close({ window = \"address:" + window.address) + "\" })";
        }
        (void)hyprland_ask("[[BATCH]]" + all, 1000ms);
    }
    const Fd answer = shell.send({"shell", "hideAll"});
    if (!dispatch("o.workspaces.focus(1)")) (void)dispatch("workspace 1");
    (void)all_ended(programs, Deadline(2s));
    if (covered) std::this_thread::sleep_for(ms(cover.left()));
    tell();

    List command;
    for (std::string_view part : way.command)
        if (!part.empty()) command.emplace_back(part);
    int code = 1;
    if (auto started = begin(std::move(command)); !started) note(started.error().text);
    else {
        const Deadline enough(2min);        // it may ask for a password
        while (!started->ended(Deadline(200ms)) && !enough.over()) tell();
        if (started->ended(Deadline(0ms))) code = started->code();
        else {
            started->send(SIGKILL);
            (void)started->code();
            note("entropy-system: " + std::string(way.command.front()) + " took too long and was stopped");
        }
    }
    if (code) {
        if (told) (void)finish({"entropy-shell", "-q", "osd", "close"}, 3s, true);
        if (covered || perhaps) (void)finish({"entropy-shell", "-q", "shell", "hideShutdownCover"}, 3s, true);
        return code;
    }
    // It goes down, and we with it. entropy-cover looks for our name meanwhile.
    if (covered) {
        std::this_thread::sleep_for(45s);
        journal("entropy-start", "The computer was told to go off 45 seconds ago and is still there. The desktop is shown again.");
        (void)finish({"entropy-shell", "-q", "shell", "hideShutdownCover"}, 3s, true);
    } else {
        std::this_thread::sleep_for(ms(word.left()));
        tell();
    }
    return 0;
}

}

int leave(Words words) {
    if (std::ranges::any_of(words, [](const std::string &word) { return word == "-h" || word == "--help"; })) { print_line(std::string(usage)); return 0; }
    auto way = words.empty() || words.size() > 2 ? ways.end() : std::ranges::find(ways, words.front(), &Way::name);
    const std::string how = words.size() > 1 ? words[1] : std::string();
    if (way == ways.end() || (!how.empty() && how != "--execute" && how != "--inhibited")) { note(usage); return 2; }
    // Its windows are to be asked about, also when the caller has no name for it or an old one: without one there would be none.
    (void)find_hyprland();
    // Apart from the terminal or the shell that this came from: both close.
    if (how.empty()) {
        List call{"systemd-run", "--user", "--collect", "--quiet", "--property=Type=exec", "--property=RuntimeMaxSec=1h", "--setenv=PATH", "--setenv=HYPRLAND_INSTANCE_SIGNATURE", "--setenv=ENTROPY_PATH"};
        call.insert(call.end(), ourselves().begin(), ourselves().end());
        call.insert(call.end(), {std::string(way->name), "--execute"});
        return become(std::move(call));
    }
    const Fd awake = way->name == "shutdown" && how == "--execute" ? stay_awake() : Fd();
    std::string why;
    const int code = go(*way, why);
    if (code && how == "--execute") say_failed(*way, why);
    return code;
}

}
