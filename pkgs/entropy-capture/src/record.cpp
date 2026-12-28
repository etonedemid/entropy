// Author: etonedemid
// Films of the screen, by gpu-screen-recorder. One process of ours stays beside it, the keeper: it sleeps until the recorder ends or
// somebody wants something. Where systemd runs the session it is a service, so that whatever becomes of the keeper, the recorder is told
// to stop and the film is finished.
#include "act.hpp"
#include "film.hpp"
#include "pick.hpp"
#include <ctime>
#include <entropy/hypr.hpp>
#include <format>
#include <sys/inotify.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>

using namespace entropy;

namespace capture {
namespace {
using std::chrono::seconds;
constexpr auto starts_within = seconds(15);     // the portal asks a person, and may take as long as he does
constexpr auto stops_within = seconds(5);
constexpr auto longest_finish = std::chrono::hours(3);
constexpr int killed = 3;                       // the keeper's code when the recorder had to be ended by force

struct Wish {
    bool desktop_audio = false, microphone = false, webcam = false, fullscreen = false;
    enum Do : std::uint8_t { toggle, stop, pause, status, state } what = toggle;
    std::string webcam_device, webcam_size = "medium", resolution;
};
Wish read(Texts words) {
    Wish w;
    auto value = [](std::string_view word) { return std::string(word.substr(word.find('=') + 1)); };
    for (const auto &word : words) {
        if (word == "--with-desktop-audio") w.desktop_audio = true;
        else if (word == "--with-microphone-audio") w.microphone = true;
        else if (word == "--with-webcam") w.webcam = true;
        else if (word.starts_with("--webcam-device=")) w.webcam_device = value(word);
        else if (word.starts_with("--webcam-size=")) w.webcam_size = value(word);
        else if (word.starts_with("--resolution=")) w.resolution = value(word);
        else if (word == "--fullscreen") w.fullscreen = true;
        else if (word == "--stop-recording") w.what = std::max(w.what, Wish::stop);
        else if (word == "--pause") w.what = std::max(w.what, Wish::pause);
        else if (word == "--status") w.what = std::max(w.what, Wish::status);
        else if (word == "--state") w.what = Wish::state;
    }
    return w;
}

// -- is something recording
struct Running {
    std::vector<pid_t> processes;       // empty: nothing
    bool ours = false;                  // it is the one whose number was written down
    explicit operator bool() const { return !processes.empty(); }
};
Running running(const Films &films) {
    if (!is_file(films.recorder)) return {recorders(), false};     // of before the number was written down, or somebody else's
    const std::string text = text_of(films.recorder, 64);
    const auto process = number<pid_t>(trim(text));
    if (!process || *process <= 0) return {};
    return {recorders(std::array{*process}), true};
}
// The one beside the recorder, to be told something or waited for. Empty when nobody is there.
Fd keeper_of(const Films &films, const State &state) {
    if (state.keeper <= 0 || !kept(films)) return {};
    Fd handle = handle_of(state.keeper);
    std::string program = link_text("/proc/" + std::to_string(state.keeper) + "/exe");
    return handle && base_name(program).starts_with("entropy-capture") ? std::move(handle) : Fd();
}
// Word that something changed in a folder: the words themselves do not matter.
void drop(const Fd &changes) {
    std::array<char, 4096> dropped;
    while (::read(changes.get(), dropped.data(), dropped.size()) > 0) {}
}

// systemd finishes the films that it keeps, and takes a moment to begin with that.
bool cared_for(const std::string &unit) {
    if (unit.empty()) return false;
    const auto state = said_by({"systemctl", "--user", "show", "--property=ActiveState", "--value", unit + ".service"});
    return state && !state->empty() && *state != "inactive" && *state != "failed";
}
void finish_behind(const Films &films) {
    if (auto file = claim(films, "", Deadline(seconds(1)))) {
        auto child = start({.words = {"setsid", self(), "finish-recording", "--claimed", *file}});
        if (child) child->leave();
    }
}
// A film whose recorder is gone, and nobody took care of it: that was a crash of everything at once.
void rescue(const Films &films) {
    if (!is_file(films.name) || kept(films) || running(films)) return;
    const State state = read_state(films);
    if ((state.keeper > 0 && !::kill(state.keeper, 0)) || cared_for(state.unit)) return;
    finish_behind(films);
}
// The notes are about one film. Who finishes the last one takes them away in a moment: before that, a new one would write over them, and
// the last one would never be finished. False: called off meanwhile.
bool last_is_taken(const Films &films) {
    const Fd changes(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    if (changes) (void)::inotify_add_watch(changes.get(), films.folder.c_str(), IN_CREATE | IN_ATTRIB | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
    for (const Deadline deadline(seconds(5)); exists(films.name); drop(changes)) {
        if (exists(films.cancel)) return false;
        if (deadline.over()) { finish_behind(films); break; }
        pollfd end{changes.get(), POLLIN, 0};
        (void)::poll(&end, 1, changes ? deadline.left() : 5);
    }
    return true;
}

// -- what to record
struct Monitors {
    Json all = Json::array();
    static Monitors ask() {
        Monitors m;
        if (const auto text = hyprland_ask("j/monitors"))
            if (auto json = Json::parse(*text)) m.all = std::move(*json);
        return m;
    }
    static double scale(const Json &m) { const double s = m["scale"].num(); return s > 0.05 && s < 50 ? s : 1; }
    static double side(const Json &m, bool wide) { return std::clamp(m[(m["transform"].integer() & 1) == (wide ? 0 : 1) ? "width" : "height"].num(), 0.0, 65536.0); }
    [[nodiscard]] std::string focused() const {
        for (const Json &m : all.items) if (m["focused"].flag) return m["name"].text;
        return {};
    }
};
// Above 4K gpu-screen-recorder leaves H.264 for HEVC, which browsers and many players do not play.
std::string cap(double width, double height) {
    if (height > width) return width > 2160 || height > 3840 ? "2160x3840" : "";
    return width > 3840 || height > 2160 ? "3840x2160" : "";
}
std::string monitor_size(const Monitors &monitors, std::string_view name) {
    for (const Json &m : monitors.all.items)
        if (name.empty() ? m["focused"].flag : m["name"].text == name)
            if (std::string capped = cap(Monitors::side(m, true), Monitors::side(m, false)); !capped.empty()) return capped;
    return "0x0";
}
std::string region_size(const Monitors &monitors, const Box &region) {
    double scale = 0;
    for (const Json &m : monitors.all.items) {
        const std::string &mirror = m["mirrorOf"].text;
        if (!mirror.empty() && mirror != "none") continue;
        const double s = Monitors::scale(m), x = m["x"].num(), y = m["y"].num();
        if (x < region.right() && x + Monitors::side(m, true) / s > region.x && y < region.bottom() && y + Monitors::side(m, false) / s > region.y) scale = std::max(scale, s);
    }
    if (scale <= 0) for (const Json &m : monitors.all.items) if (m["focused"].flag) scale = Monitors::scale(m);
    if (scale <= 0) scale = 1;
    return cap(std::round(region.w * scale), std::round(region.h * scale));
}

// AMD's Polaris cards can hang while they encode, and take the desktop with them: amdgpu's POLARIS10, 11, 12 and VEGAM. From /sys,
// because lspci would wake a card that sleeps.
bool encodes_badly() {
    constexpr auto cards = std::to_array<std::uint16_t>({
        0x67c0, 0x67c1, 0x67c2, 0x67c4, 0x67c7, 0x67c8, 0x67c9, 0x67ca, 0x67cc, 0x67cf, 0x67d0, 0x67d4, 0x67df, 0x6fdf, 0x67e0, 0x67e1, 0x67e3, 0x67e7, 0x67e8, 0x67e9, 0x67eb, 0x67ef, 0x67ff,
        0x6980, 0x6981, 0x6985, 0x6986, 0x6987, 0x698f, 0x6995, 0x6997, 0x699f, 0x694c, 0x694e, 0x694f});
    const std::string folder = or_else("ENTROPY_PCI_DEVICES_PATH", "/sys/bus/pci/devices");
    auto hex = [](const std::string &file) {
        const std::string text = text_of(file, 64);
        const auto line = trim(first_line(text));
        return line.starts_with("0x") ? number<std::uint16_t>(line.substr(2), 16).value_or(0) : std::uint16_t(0);
    };
    return std::ranges::any_of(entries(folder), [&](const Entry &e) {
        const std::string device = folder + "/" + e.name;
        return hex(device + "/vendor") == 0x1002 && std::ranges::contains(cards, hex(device + "/device"));
    });
}

// The camera's window, by the script's own lines. It goes on when the script is done.
int webcam(const Films &films, std::vector<std::string> words) {
    if (words.front() == "stop") ::unlink(films.camera.c_str());
    else (void)write_file(films.camera, "");
    words.insert(words.begin(), "/usr/lib/entropy/capture-webcam");
    auto done = run({.words = std::move(words), .time = seconds(30), .complain = true});
    if (!done) note(done.error().text);
    return done ? done->code : 1;
}

// -- the keeper
void say_to_systemd(std::string_view word) {
    const std::string path = environment("NOTIFY_SOCKET");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const std::span room(address.sun_path);
    if (path.empty() || path.size() >= room.size()) return;
    std::ranges::copy(path, room.begin());
    if (path.starts_with('@')) room.front() = '\0';
    const Fd fd(::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    const auto size = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size());
    (void)::sendto(fd.get(), word.data(), word.size(), MSG_NOSIGNAL, reinterpret_cast<const sockaddr *>(&address), size);
}

// The recorder, which is told to stop when we are gone, whatever took us.
pid_t start_recorder(std::vector<std::string> words, const std::string &log) {
    auto argv = detail::pointers(words);
    const Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR)), said(log.empty() ? -1 : open_raw(AT_FDCWD, log, O_WRONLY | O_CREAT | O_APPEND, 0600));
    const pid_t keeper = ::getpid(), child = ::fork();
    if (child) return child;
    // Between here and exec only what is safe in a copy of a process.
    ::prctl(PR_SET_PDEATHSIG, SIGINT);
    if (::getppid() != keeper) ::_exit(126);
    for (const int fd : {0, 1, 2}) ::dup2(fd == 2 && said ? said.get() : nothing.get(), fd);
    // It hears signals as usual, also when whoever started us ignores some, as a shell does for what runs behind it.
    for (const int s : {SIGINT, SIGTERM, SIGHUP, SIGUSR2, SIGPIPE}) (void)::signal(s, SIG_DFL);
    sigset_t none;
    ::sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    ::execvp(argv.front(), argv.data());
    ::_exit(127);
}

struct Task {
    std::string file, unit;
    bool portal = false;
    std::vector<std::string> recorder;
    std::optional<Fd> pipe;         // without systemd: where the one who starts it listens
};
// Its code: 0 a film is there, 1 none ever was, 3 the recorder was ended by force.
int keep(const Films &films, Task task) {
    // Held for as long as we live, and nobody else has it.
    auto lock = Lock::take(films.state_lock, Deadline(seconds(5)));
    if (!lock) { note(lock.error().text); return 1; }
    sigset_t mine;
    ::sigemptyset(&mine);
    for (const int s : {SIGTERM, SIGINT, SIGHUP, SIGUSR2}) ::sigaddset(&mine, s);
    ::sigprocmask(SIG_BLOCK, &mine, nullptr);
    const Fd signals(::signalfd(-1, &mine, SFD_CLOEXEC | SFD_NONBLOCK)), changes(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    const std::string folder(folder_of(task.file));
    if (!signals || !changes || ::inotify_add_watch(changes.get(), folder.c_str(), IN_CREATE | IN_MOVED_TO) < 0) { note("cannot watch " + folder); return 1; }

    const std::string log = environment("ENTROPY_SCREENRECORD_DEBUG") == "true" ? films.log : "";
    const pid_t recorder = start_recorder(task.recorder, log);
    if (recorder < 0) { note("there is no room for the recorder"); return 1; }
    const Fd handle = handle_of(recorder);
    if (!handle) { ::kill(recorder, SIGKILL), (void)::waitpid(recorder, nullptr, 0); return 1; }
    auto tell = [&](int signal) { (void)::pidfd_send_signal(handle.get(), signal, nullptr, 0); };

    State state{.keeper = ::getpid(), .unit = task.unit, .paused = false};
    bool recording = false, stopping = false, forced = false;
    std::optional<Deadline> late;
    if (!task.portal) late.emplace(starts_within);
    for (;;) {
        std::array<pollfd, 4> ends{pollfd{handle.get(), POLLIN, 0}, pollfd{signals.get(), POLLIN, 0}, pollfd{recording ? -1 : changes.get(), POLLIN, 0}, pollfd{task.pipe && !stopping ? task.pipe->get() : -1, 0, 0}};
        if (::poll(ends.data(), ends.size(), late ? late->left() : -1) < 0 && errno != EINTR) break;
        if (ends[0].revents) break;
        if (ends[1].revents) {
            signalfd_siginfo got{};
            if (::read(signals.get(), &got, sizeof got) == static_cast<ssize_t>(sizeof got)) {
                if (got.ssi_signo == SIGUSR2) {
                    if (recording && !stopping) tell(SIGUSR2), state.paused = !state.paused, (void)write_state(films, state), refresh_sign();
                } else if (!stopping) stopping = true, tell(recording ? SIGINT : SIGTERM), late.emplace(recording ? stops_within : seconds(2));
            }
        }
        // Who wanted this film has gone before it began, or called it off.
        if (ends[3].revents && !stopping) stopping = true, tell(SIGTERM), late.emplace(seconds(2));
        if (!recording) drop(changes);
        if (!recording && !stopping && is_file(task.file)) {
            recording = true;
            late.reset();
            // Written down before anybody hears that it runs.
            for (const auto &[path, text] : {std::pair{films.name, task.file}, std::pair{films.recorder, std::to_string(recorder)}})
                if (auto done = write_file(path, text + "\n"); !done) note(done.error().text);
            if (auto done = write_state(films, state); !done) note(done.error().text);
            if (task.pipe) (void)write_all(*task.pipe, ".", "the answer"), task.pipe.reset();
            else say_to_systemd("READY=1");
            refresh_sign();
        }
        if (late && late->over()) {
            if (stopping) tell(SIGKILL), forced = true, late.reset();
            else stopping = true, tell(SIGTERM), late.emplace(seconds(2));      // it never began
        }
    }
    (void)::waitpid(recorder, nullptr, 0);
    // What comes from here on does not end us, and those we start hear it as usual: a program does not inherit a function.
    for (const int s : {SIGTERM, SIGINT, SIGHUP, SIGUSR2}) (void)std::signal(s, [](int) {});
    ::sigprocmask(SIG_UNBLOCK, &mine, nullptr);
    if (!recording) { ::unlink(task.file.c_str()); return 1; }
    return forced ? killed : 0;
}

// One film is finished at a time. Until then the next one lies there as it was recorded.
void finish_in_turn(const Films &films, const std::string &file) {
    const auto work = Lock::take(films.state + "-finish.lock", Deadline(longest_finish));
    if (!work) note(work.error().text);
    finish(films, file);
}
// A claimed film: takes it over from the recorder and makes it ready. BY: who started it, when that is known.
void complete(const Films &films, const std::string &file, pid_t by, bool forced) {
    // The camera's window was there for this film alone. Another may begin with one from now on.
    if (is_file(films.camera)) (void)webcam(films, {"stop"});
    refresh_sign();
    if (unwanted(films, by)) { ::unlink(file.c_str()); return; }
    if (forced) say_killed();
    else finish_in_turn(films, file);
}

// -- start
bool with_systemd() { return exists(session_folder() + "/systemd/private") && !program("systemd-run").empty(); }

// Until READY has something to say. False: somebody wants it to stop before that.
bool wait_for(const Fd &ready_end, const Films &films) {
    const Fd changes(::inotify_init1(IN_CLOEXEC | IN_NONBLOCK));
    if (changes) (void)::inotify_add_watch(changes.get(), films.folder.c_str(), IN_CREATE | IN_ATTRIB | IN_MOVED_TO);
    for (;;) {
        if (exists(films.cancel)) return false;
        std::array<pollfd, 2> ends{pollfd{ready_end.get(), POLLIN, 0}, pollfd{changes.get(), POLLIN, 0}};
        if (::poll(ends.data(), ends.size(), -1) < 0 && errno != EINTR) return true;
        if (ends[0].revents) return true;
        drop(changes);
    }
}

// What the service gets of our surroundings: systemd knows only what the session told it, and the owner may set the ways to his
// graphics card, his sound or his folders in Hyprland's settings alone.
std::vector<std::string> for_the_recorder() {
    constexpr auto whole = std::to_array<std::string_view>({"PATH", "WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY", "HYPRLAND_INSTANCE_SIGNATURE", "DBUS_SESSION_BUS_ADDRESS", "LANG", "LANGUAGE", "TZ", "DRI_PRIME", "LD_LIBRARY_PATH"});
    constexpr auto fronts = std::to_array<std::string_view>({"XDG_", "LC_", "ENTROPY_", "LIBVA_", "VDPAU_", "NVD_", "NVIDIA_", "CUDA_", "__GL", "__NV_", "__EGL_", "__VK_", "EGL_", "GBM_", "LIBGL_", "MESA_", "GALLIUM_", "VK_", "RADV_", "AMD_", "ANV_",
        "INTEL_", "PIPEWIRE_", "PULSE_", "ALSA_"});
    std::vector<std::string> out;
    for (const auto &one : detail::surroundings({})) {
        const std::string name = one.substr(0, one.find('='));
        if (!std::ranges::contains(whole, name) && std::ranges::none_of(fronts, [&](std::string_view f) { return name.starts_with(f); })) continue;
        // For one that it does not take, systemd refuses the whole call.
        const bool taken = name.size() + 1 < one.size() && one.size() < 1U << 16U && json_read::valid_utf8(one) && std::ranges::none_of(one, [](char c) { return (c >= 0 && c < ' ' && c != '\t' && c != '\n') || c == 127; })
            && std::ranges::all_of(name, [](char c) { return is_digit(c) || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; });
        if (taken) out.push_back(name);
    }
    return out;
}

constexpr std::string_view unit_front = "entropy-recording-";       // and the number of who starts it
enum class Began : std::uint8_t { yes, no, cancelled };
Began begin_with_systemd(const Films &films, Task task) {
    task.unit = std::string(unit_front) + std::to_string(::getpid());
    const std::string us = self();
    // It ends with the session. When the keeper dies, the recorder has 20 seconds to close its film; the finishing asks for more.
    std::vector<std::string> words{"systemd-run", "--user", "--quiet", "--collect", "--unit=" + task.unit, "--service-type=notify", "--description=Recording the screen",
        "--property=NotifyAccess=exec", "--property=TimeoutStartSec=infinity", "--property=TimeoutStopSec=20", "--property=KillSignal=SIGINT", "--property=PartOf=graphical-session.target",
        "--property=ExecStopPost=" + us + " finish-recording " + task.unit};
    for (const auto &name : for_the_recorder()) words.push_back("--setenv=" + name);
    words.insert(words.end(), {"--", us, "keep-recording", task.file, task.unit, task.portal ? "portal" : "screen"});
    // It comes back when the recording runs, or when that failed.
    auto child = start({.words = with(std::move(words), task.recorder), .answer = true, .complain = true});
    if (!child) { note(child.error().text); return Began::no; }
    const bool go_on = wait_for(child->out, films);
    if (!go_on) {
        (void)run({.words = {"systemctl", "--user", "stop", task.unit}, .time = seconds(30)});
        ::unlink(task.file.c_str());
        return Began::cancelled;
    }
    const auto code = child->wait(Deadline(seconds(20)));
    // Whoever says no to the portal has not met an error.
    return code && *code == 0 ? Began::yes : task.portal ? Began::cancelled : Began::no;
}
Began begin_alone(const Films &films, const Task &task) {
    // Started anew: a mere copy of us would hold our lock, and the pictures of all screens, for as long as it records.
    auto child = start({.words = with({self(), "keep-recording", task.file, "", task.portal ? "portal" : "screen"}, task.recorder), .answer = true, .complain = true});
    if (!child) { note(child.error().text); return Began::no; }
    if (!wait_for(child->out, films)) {
        child->out.reset();
        (void)child->wait(Deadline(seconds(10)));
        ::unlink(task.file.c_str());
        return Began::cancelled;
    }
    std::array<char, 1> said{};
    if (::read(child->out.get(), said.data(), said.size()) != 1) return task.portal ? Began::cancelled : Began::no;
    child->leave();
    return Began::yes;
}

std::string now(const char *how) {
    const std::time_t second = std::time(nullptr);
    std::tm parts{};
    ::localtime_r(&second, &parts);
    std::array<char, 64> out{};
    return {out.data(), std::strftime(out.data(), out.size(), how, &parts)};
}

Began begin(const Wish &wish, Texts words, const Films &films, const std::string &folder) {
    Task task;
    std::vector<std::string> what;
    std::string target;                         // as the camera's window wants it
    const bool portal = environment("ENTROPY_SCREENRECORD_USE_PORTAL") == "true";
    const Monitors monitors = Monitors::ask();
    auto monitor = [&](const std::string &name) {
        target = "monitor:" + name;
        what = {"-w", name, "-s", wish.resolution.empty() ? monitor_size(monitors, name) : wish.resolution};
    };
    if (portal) target = "portal", what = {"-w", "portal", "-s", wish.resolution.empty() ? monitor_size(monitors, "") : wish.resolution};
    else if (wish.fullscreen) monitor(monitors.focused());
    else {
        auto taken = take(Mode::smart, false);
        if (!taken) { note(taken.error().text); return Began::no; }
        if (!*taken || exists(films.cancel)) return Began::cancelled;
        const Box place = (*taken)->choice.place;
        std::string whole;
        for (const auto &s : (*taken)->desk->screens) if (!s.gone && s.place == place) whole = s.name;
        if (!whole.empty()) monitor(whole);
        else {
            // In the desktop's units: the recorder knows the screens' scales itself.
            const std::string region = std::format("{}x{}+{}+{}", place.w, place.h, place.x, place.y), size = wish.resolution.empty() ? region_size(monitors, place) : wish.resolution;
            target = "region:" + region;
            what = {"-w", region};
            if (!size.empty()) what.insert(what.end(), {"-s", size});
        }
    }
    if (wish.webcam) (void)webcam(films, {"start", target, wish.webcam_size, wish.webcam_device});
    if (exists(films.cancel)) return Began::cancelled;

    const std::string front = folder + "/screenrecording-" + now("%Y-%m-%d_%H-%M-%S");
    task.file = front + ".mp4";
    for (int i = 2; exists(task.file) && i < 100; ++i) task.file = front + "-" + std::to_string(i) + ".mp4";
    task.portal = portal;
    task.recorder = with({"gpu-screen-recorder"}, what);
    if (encodes_badly()) task.recorder.insert(task.recorder.end(), {"-encoder", "cpu"});
    task.recorder.insert(task.recorder.end(), {"-k", "auto", "-f", "60", "-fm", "cfr", "-fallback-cpu-encoding", "yes", "-o", task.file});
    // One track for both: players play one at a time.
    std::string sound = wish.desktop_audio ? "default_output" : "";
    if (wish.microphone) sound += sound.empty() ? "default_input" : "|default_input";
    if (!sound.empty()) task.recorder.insert(task.recorder.end(), {"-a", sound, "-ac", "aac"});
    if (environment("ENTROPY_SCREENRECORD_DEBUG") == "true") {
        std::string line = "===== " + now("%Y-%m-%d %H:%M:%S") + " args:";
        for (const auto &word : words) line += " " + word;
        if (const Fd log(open_raw(AT_FDCWD, films.log, O_WRONLY | O_CREAT | O_APPEND, 0600)); log)
            (void)write_all(log, line + " backend: gpu-screen-recorder target: " + target + " =====\n", "the log");
    }
    return with_systemd() ? begin_with_systemd(films, std::move(task)) : begin_alone(films, task);
}

// -- stop
int stop(const Films &films, const Running &now, std::optional<Lock> &turn) {
    // Sound that the script put together for wf-recorder has to be taken apart by it.
    if (is_file(films.modules)) { turn.reset(); return become_script("capture-screenrecording", std::array<std::string, 1>{"--stop-recording"}); }
    const State state = read_state(films);
    std::string file = text_of(films.name, 4096);
    while (file.ends_with('\n')) file.pop_back();
    std::vector<Fd> handles;
    for (const pid_t p : now.processes) handles.push_back(handle_of(p));
    const Fd keeper = keeper_of(films, state);
    if (now.ours && keeper) {
        if (!state.unit.empty()) (void)run({.words = {"systemctl", "--user", "stop", "--no-block", state.unit}});
        else (void)::pidfd_send_signal(keeper.get(), SIGTERM, nullptr, 0);
        (void)all_ended(handles, Deadline(stops_within + seconds(3)));
        if (!state.unit.empty()) (void)ready(keeper, POLLIN, Deadline(seconds(3)));
        // From here on another one may be started, while this one is finished.
        turn.reset();
        if (state.unit.empty()) (void)ready(keeper, POLLIN, Deadline(longest_finish));
        else (void)run({.words = {"systemctl", "--user", "stop", state.unit}, .time = longest_finish});
    } else {
        // Nobody keeps it: begun by the script, or its keeper is gone.
        for (const pid_t p : now.processes) (void)signal_recorder(p, SIGINT);
        const bool ended = all_ended(handles, Deadline(stops_within));
        if (!ended) for (const pid_t p : now.processes) (void)signal_recorder(p, SIGKILL);
        const auto claimed = claim(films, "", Deadline(seconds(5)));
        for (const auto *path : {&films.recorder, &films.state}) ::unlink(path->c_str());
        (void)webcam(films, {"stop"});
        refresh_sign();
        if (!ended) say_killed();
        else if (claimed) finish_in_turn(films, *claimed);
        if (!ended) return 0;
    }
    if (is_file(file)) print_line(file);
    return 0;
}
}

int keep_recording(Texts words) {
    if (words.size() < 4) { note("keep-recording FILE UNIT portal|screen RECORDER..."); return 2; }
    auto films = Films::here();
    if (!films) { note(films.error().text); return 1; }
    Task task{.file = words[0], .unit = words[1], .portal = words[2] == "portal", .recorder = {words.begin() + 3, words.end()}, .pipe = std::nullopt};
    if (!task.unit.empty()) return keep(*films, std::move(task));
    // Without systemd nobody comes after us: we finish the film ourselves.
    task.pipe.emplace(::fcntl(1, F_DUPFD_CLOEXEC, 3));
    if (Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR)); nothing) for (const int fd : {0, 1, 2}) (void)::dup2(nothing.get(), fd);
    const pid_t starter = ::getppid();
    (void)!::chdir("/");
    const int code = keep(*films, std::move(task));
    if (code == 1) return code;
    if (const auto file = claim(*films, "", Deadline(seconds(5)))) complete(*films, *file, starter, code == killed);
    return code;
}

int finish_recording(Texts words) {
    const bool claimed = !words.empty() && words.front() == "--claimed";
    if (claimed) words = words.subspan(1);
    if (words.size() != 1) { note("finish-recording UNIT, or --claimed FILE"); return 2; }
    auto films = Films::here();
    if (!films) { note(films.error().text); return 1; }
    // systemd would end us with the recorder's 20 seconds.
    if (!claimed) say_to_systemd("EXTEND_TIMEOUT_USEC=" + std::to_string(std::chrono::microseconds(longest_finish).count()));
    // Taken before the wait for others: until it is, the next film can neither be told from this one nor be called off in time.
    const auto file = claimed ? std::optional(words.front()) : claim(*films, words.front(), Deadline(seconds(5)));
    // Nothing to claim: it never began, or it is finished already.
    if (!file) { refresh_sign(); return 0; }
    std::string_view by = words.front();
    by.remove_prefix(by.starts_with(unit_front) ? unit_front.size() : by.size());
    complete(*films, *file, number<pid_t>(by).value_or(0), environment("EXIT_CODE") == "exited" && environment("EXIT_STATUS") == std::to_string(killed));
    return 0;
}

int record(Texts words) {
    const Wish wish = read(words);
    if (!std::ranges::contains(std::to_array<std::string_view>({"small", "medium", "large"}), wish.webcam_size)) {
        (void)write_all(2, "Invalid webcam size: " + wish.webcam_size + " (expected small, medium, or large)\n", "a note");
        return 1;
    }
    auto films = Films::here();
    if (!films) { note(films.error().text); return 1; }
    // Its recorder ended by itself: the script takes the sound apart when it is asked how things stand.
    if (is_file(films->modules) && is_file(films->recorder) && !running(*films))
        (void)run({.words = {script_file("capture-screenrecording"), "--status"}, .time = seconds(10)});
    if (wish.what == Wish::status || wish.what == Wish::state) {
        const Running now = running(*films);
        // Whoever starts or stops one takes care of it himself. The script holds that lock until the film is finished.
        if (!now && !held(films->lock)) rescue(*films);
        // A recorder may be there for a while before it takes the first picture.
        const bool begins = !now.ours && is_file(films->starting);
        if (wish.what == Wish::state) print_line(begins ? "starting" : !now ? "idle" : now.ours && read_state(*films).paused ? "paused" : "recording");
        return now ? 0 : 1;
    }
    if (wish.what == Wish::pause) {
        const Running now = running(*films);
        if (const Fd keeper = now.ours ? keeper_of(*films, read_state(*films)) : Fd()) return ::pidfd_send_signal(keeper.get(), SIGUSR2, nullptr, 0) ? 1 : 0;
        bool one = false;
        for (const pid_t p : now.processes) one = (hears(p, SIGUSR2) && signal_recorder(p, SIGUSR2)) || one;
        return one ? 0 : 1;
    }
    const std::string folder = from_root(or_else("ENTROPY_SCREENRECORD_DIR", user_folder("XDG_VIDEOS_DIR", "Videos")));
    if (!is_folder(folder)) { notice({"-u", "critical", "-t", "3000", word("noRecordingDir", {folder})}); return 1; }

    // One at a time changes what runs. A start that still picks or waits for its recorder is cancelled, not waited for: the second press
    // of a key would begin another recording.
    std::optional<Lock> turn;
    if (auto got = Lock::take(films->lock, Deadline(seconds(1)))) turn.emplace(std::move(*got));
    else {
        (void)Fd(open_raw(AT_FDCWD, films->cancel, O_WRONLY | O_CREAT, 0600));
        (void)::utimensat(AT_FDCWD, films->cancel.c_str(), nullptr, 0);
        (void)tell("cancel");
        if (starter(*films)) return 0;
        auto later = Lock::take(films->lock, Deadline(longest_finish));
        if (!later) { note(later.error().text); return 1; }
        turn.emplace(std::move(*later));
        if (::unlink(films->cancel.c_str())) return 0;      // the start took it for itself
    }
    if (const Running now = running(*films)) return stop(*films, now, turn);
    rescue(*films);
    if (wish.what == Wish::stop) return 1;

    if (program("gpu-screen-recorder").empty() && !program("wf-recorder").empty()) { turn.reset(); return become_script("capture-screenrecording", words); }
    // The number of one that is gone would hide this one until it has written down its own.
    for (const auto *path : {&films->cancel, &films->recorder}) ::unlink(path->c_str());
    if (auto done = write_file(films->starting, std::to_string(::getpid()) + "\n"); !done) { note(done.error().text); return 1; }
    const Began began = last_is_taken(*films) ? begin(wish, words, *films, folder) : Began::cancelled;
    ::unlink(films->starting.c_str());
    if (began == Began::yes) {
        // Cancelled at the very moment it began: whoever did that has gone, so it ends here.
        if (!::unlink(films->cancel.c_str()))
            if (const Running now = running(*films)) return stop(*films, now, turn);
        return 0;
    }
    if (wish.webcam) (void)webcam(*films, {"stop"});
    ::unlink(films->cancel.c_str());
    // A card that gpu-screen-recorder does not know.
    if (began == Began::no && !program("wf-recorder").empty()) { turn.reset(); return become_script("capture-screenrecording", words); }
    if (began == Began::no) notice({"-u", "critical", "-t", "5000", word("recordingError")});
    return 0;
}

// entropy-capture-screenrecording-process [--pid N]... [--signal INT|KILL]
int recorder(Texts words) {
    auto usage = [] {
        (void)write_all(2, "Usage: entropy-capture-screenrecording-process [--pid <pid>]... [--signal INT|KILL]\n", "a note");
        return 2;
    };
    std::vector<pid_t> wanted;
    int signal = 0;
    for (; !words.empty(); words = words.subspan(2)) {
        if (words.size() < 2) return usage();
        if (words[0] == "--pid") {
            std::string_view digits = words[1];
            if (digits.empty() || !std::ranges::all_of(digits, is_digit)) return usage();
            digits.remove_prefix(std::min(digits.find_first_not_of('0'), digits.size() - 1));
            const auto process = number<pid_t>(digits);
            if (!process || *process > 4194304) return usage();
            if (!std::ranges::contains(wanted, *process)) wanted.push_back(*process);
        } else if (words[0] == "--signal") {
            if (words[1] != "INT" && words[1] != "KILL") return usage();
            signal = words[1] == "INT" ? SIGINT : SIGKILL;
        } else return usage();
    }
    const auto found = recorders(wanted);
    if (found.empty()) return 1;
    if (!signal) return 0;
    bool one = false;
    for (const pid_t p : found) one = signal_recorder(p, signal) || one;
    return one ? 0 : 1;
}

}
