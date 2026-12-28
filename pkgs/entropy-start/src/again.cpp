// Author: etonedemid
// entropy-restart-shell: ends the shell, starts it anew the way the session does, and keeps a still of each screen in front meanwhile.
#include "bus.hpp"
#include "pass.hpp"
#include "program.hpp"
#include "shellplace.hpp"
#include "start.hpp"
#include "windows.hpp"

using namespace entropy;
using namespace std::chrono_literals;

namespace start {
namespace {

void wait_until(const Deadline &deadline, ms step, auto done) {
    while (!done() && !deadline.over()) std::this_thread::sleep_for(step);
}

// A caller from outside knows no display, or an older one: Hyprland's own note has its process, and the name of its display.
void find_display() {
    auto is_socket = [&](const std::string &display) {
        auto is = display.empty() ? std::nullopt : status(display.starts_with('/') ? display : session_folder() + "/" + display);
        return is && S_ISSOCK(is->st_mode);
    };
    if (is_socket(environment("WAYLAND_DISPLAY"))) return;
    ::unsetenv("WAYLAND_DISPLAY");
    const std::string note = text_of(hyprland_folder() + "/hyprland.lock", 4096);
    if (auto all = lines(note); all.size() > 1 && is_socket(std::string(all[1]))) ::setenv("WAYLAND_DISPLAY", std::string(all[1]).c_str(), 1);
}

// What a caller from outside the session does not know, ssh or a service: where its sockets are, and which display is its own.
struct Surroundings {
    std::string root;       // the session's ENTROPY_PATH. A caller's own may be another since somebody linked a source tree
    bool hyprland = false;  // is there one that can start a shell?
    Surroundings() {
        // Without the folder systemctl does not find the session either.
        if (const std::string usual = "/run/user/" + std::to_string(::getuid()); environment("XDG_RUNTIME_DIR").empty() && is_folder(usual)) ::setenv("XDG_RUNTIME_DIR", usual.c_str(), 1);
        const std::string session = said_by({"systemctl", "--user", "show-environment"}).value_or(std::string());
        auto value = [&](std::string_view name) {
            std::string out;
            for (std::string_view line : lines(session))
                if (line.starts_with(name)) out = line.substr(name.size());
            return out;
        };
        root = value("ENTROPY_PATH=");
        if (root.empty()) root = usual_root();
        ::setenv("ENTROPY_PATH", root.c_str(), 1);
        hyprland = find_hyprland();
        find_display();
    }
};

// Holds a still of each screen while the bar and the wallpaper are away, and fades into the new shell when this goes.
class Cover {
    std::string socket;
    std::optional<Program> program;
public:
    explicit Cover(const std::string &folder) : socket(hyprland_folder() + "/restart-cover.sock") {
        // Without a display Qt ends in a crash. A session that waits behind a dead lock has no desktop to hold.
        if (environment("WAYLAND_DISPLAY").empty() || environment("XDG_RUNTIME_DIR").empty() || hyprland_folder().empty()) return;
        ::unlink(socket.c_str());
        auto started = begin({"quickshell", "-n", "-p", folder + "/restart-cover.qml"}, {"QT_QPA_PLATFORM=wayland", "QS_DISABLE_FILE_WATCHER=1", "QS_NO_RELOAD_POPUP=1", "QS_DISABLE_CRASH_HANDLER=1"}, true);
        if (!started) return;
        program = std::move(*started);
        // It is there once it has every still.
        wait_until(Deadline(2s), 10ms, [&] { return exists(socket) || !up(); });
    }
    ~Cover() {
        if (!program) return;
        const Deadline soon(1s);
        if (auto line = connect_unix(socket, soon)) (void)say(*line, "reveal\n", soon);
    }
    Cover(const Cover &) = delete;
    Cover &operator=(const Cover &) = delete;
    [[nodiscard]] bool up() const { return program && !program->ended(Deadline(0ms)); }
};

// The desktop's shells, one from another source tree too: while it is there it keeps the notices and the password prompt from the new one.
// Only what lies in a tree of the desktop counts, so somebody's own Quickshell stays. A tree may be gone while its shell runs on; then the
// ENTROPY_PATH that it was started with names it.
std::vector<Program> shells() {
    std::vector<Program> out;
    // Without a language of UTF-8 it begins with a warning, and that is no JSON.
    const std::string said = said_by({"quickshell", "list", "-a", "-j"}, 5s, {"LC_ALL=C.UTF-8"}).value_or(std::string());
    const auto all = json_of(said);
    if (!all || all->type != Json::Array) return out;
    for (const Json &one : all->items) {
        constexpr std::string_view file = "/shell/shell.qml";
        const Json &path = one["config_path"];
        const long pid = one["pid"].integer();
        if (!path.is_string() || !path.text.ends_with(file) || pid < 2 || pid > INT_MAX) continue;
        const std::string tree = path.text.substr(0, path.text.size() - file.size());
        const std::string around = std::string(1, '\0') + text_of("/proc/" + std::to_string(pid) + "/environ", text_limit);
        if (tree + "/shell" == plain_shell || tree == plain_root() || !program(tree + "/bin/entropy-launch-shell").empty() || around.contains(std::string(1, '\0') + "ENTROPY_PATH=" + tree + std::string(1, '\0')))
            out.emplace_back(static_cast<pid_t>(pid), false);
    }
    return out;
}

bool is_watchman(const std::string &folder) { return words_of(folder).contains(std::string("/entropy-launch-shell") + '\0'); }

void end_shells(const std::string &usual) {
    auto old = shells();
    // A frozen one answers neither us nor the wish to end. A living one may take longer than some seconds to take a large bar apart.
    const bool alive = ask_shell(shell_socket(usual), {"shell", "ping"}, 2s).has_value();
    const Deadline enough(alive ? 30s : 6s);
    std::vector<Program> asked;
    for (const auto &one : old)
        if (auto kill = begin({"quickshell", "kill", "--pid", std::to_string(one.number())}, {}, true)) asked.push_back(std::move(*kill));
    if (!all_ended(old, enough))
        for (const auto &one : old) {
            if (one.ended(Deadline(0ms))) continue;
            // What would start it again goes first.
            if (const long parent = parent_of(one.number()); parent > 1 && is_watchman("/proc/" + std::to_string(parent))) Program(static_cast<pid_t>(parent), false).send(SIGTERM);
            one.send(SIGKILL);
        }
    (void)all_ended(old, Deadline(5s));
    for (auto &one : asked) {
        if (!one.ended(Deadline(1s))) one.send(SIGKILL);
        (void)one.code();
    }
    // The shell's clean end is theirs too. One that is between two attempts has no shell and would start one beside ours.
    std::vector<Program> watchmen;
    for (pid_t one : processes(is_watchman)) watchmen.emplace_back(one, false);
    if (all_ended(watchmen, Deadline(500ms))) return;
    for (const auto &one : watchmen) one.send(SIGTERM);
    (void)all_ended(watchmen, Deadline(12s));
}

// The locker loads late, and may refuse at first: ask until Hyprland has the lock for sure.
bool lock_again(const std::string &socket) {
    bool secure = false;
    wait_until(Deadline(30s), 100ms, [&] {
        const auto said = ask_shell(socket, {"lock", "status"});
        const auto now = said ? Json::parse(*said) : std::nullopt;
        secure = now && (*now)["secure"].truthy();
        if (!secure && !(now && (*now)["requested"].truthy())) (void)ask_shell(socket, {"lock", "lock"});
        return secure;
    });
    return secure;
}

}

int restart_shell(Words) {
    const Surroundings here;
    const std::string folder = here.root + "/shell";
    if (!is_file(folder + "/shell.qml")) { note("Shell config not found: " + folder); return 1; }
    // Only Hyprland starts the new one: to end the old one without it would leave nothing.
    if (!here.hyprland) { note("No Hyprland is there to start the shell."); return 1; }
    // Who else wants a new shell now gets it after this one.
    const auto turn = Lock::take(restart_lock(), Deadline(100s));
    if (!turn && is_file(restart_lock())) { note("The shell is being restarted already."); return 1; }
    std::string socket = shell_socket(here.root);

    // To restart a living locker would take the lock screen away and leave the session behind Hyprland's own, which nobody can open.
    // But where the shell has died with the lock, or the new one does not hold it, a restart that locks again is the only way back in.
    const bool relock = session_locked({}) == 0;
    if (relock) {
        const auto said = ask_shell(socket, {"lock", "status"});
        const auto now = said ? Json::parse(*said) : std::nullopt;
        if (now && ((*now)["secure"].truthy() || (*now)["requested"].truthy())) { note("Refusing to restart the shell while the session is locked."); return 1; }
    }
    const bool had_notices = notices_ready();
    std::optional<Cover> cover;
    if (!relock) cover.emplace(folder);
    // A terminal that closes, or a Ctrl+C, would leave the desktop between two shells and without one.
    for (int one : {SIGHUP, SIGINT, SIGTERM}) std::signal(one, SIG_IGN);
    end_shells(here.root);

    // From Hyprland, so that the shell gets the session's own environment and not the one of a terminal or of ssh.
    if (std::string said; !dispatch("hl.dsp.exec_cmd(\"entropy-launch-shell\")", &said)) note("Hyprland does not start the shell: " + said);
    for (int one : {SIGHUP, SIGINT, SIGTERM}) std::signal(one, SIG_DFL);
    // It answers when its plugins have loaded, which takes a large bar more than ten seconds.
    const List ping{"shell", "ping"}, drawn{"shell", "desktopReady"};
    bool answers = false;
    wait_until(Deadline(60s), 20ms, [&] {
        // A Hyprland that has only just started has no display at first, and the shell's socket is named after it.
        if (environment("WAYLAND_DISPLAY").empty()) find_display(), socket = shell_socket(here.root);
        return answers = ask_shell(socket, ping).has_value();
    });
    if (!answers) { note("The shell did not become ready after restart."); return 1; }
    // And its bar and wallpaper come after that: without them the cover would fade into an empty desktop.
    if (cover) wait_until(Deadline(3s), 20ms, [&] { return !cover->up() || ask_shell(socket, drawn) == "true"; });
    // Somebody may wait in front of the lock: this depends on nothing else.
    if (relock && !lock_again(socket)) { note("The shell restarted, but the session lock was not re-secured."); return 1; }
    cover.reset();
    if (had_notices) {
        bool ready = false;
        wait_until(Deadline(2s), 50ms, [&] { return ready = notices_ready(); });
        if (!ready) { note("The shell restarted, but its notification service did not become ready."); return 1; }
    }
    // An invitation (fingerprint, dictation) went with the old shell, and what waits for its answer would wait for good.
    (void)finish({"systemctl", "--user", "try-restart", "entropy-*-invitation.service"}, 20s, true);
    return 0;
}

}
