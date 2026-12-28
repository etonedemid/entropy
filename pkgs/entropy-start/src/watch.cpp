// Author: etonedemid
// entropy-launch-shell: starts the shell with its log in the journal, and starts it again when it dies. A clean end is a deliberate
// stop, and a signal to us means that the session is going. When the restyled shell does not load, the plain one takes over.
//
// Quickshell's own reloading and its window after a crash are off: it would load a half-written update, and the window would take the
// keys. Its memory is kept tight, 110 MB less of it on a computer with 16 GB; the shell cleans MALLOC_CONF for what it starts.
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

constexpr std::string_view log_name = "entropy-shell";
constexpr std::string_view units = "/var/lib/entropy/desktop.units", library = "/usr/lib/entropy/boot/entropy-units.so";
const List quiet{"QS_DISABLE_FILE_WATCHER=1", "QS_NO_RELOAD_POPUP=1", "QS_DISABLE_CRASH_HANDLER=1"};

bool readable(std::string_view path) { return !::access(std::string(path).c_str(), R_OK); }

Result<Program> start_shell(const std::string &root, const std::string &folder, bool plain) {
    List words{"systemd-cat", "-t", std::string(log_name), "--"};
    // The shell's files, compiled beforehand (entropy-units). `env` sets this for quickshell alone, which clears it at once.
    if (!plain && readable(units) && readable(library)) words.insert(words.end(), {"env", "LD_PRELOAD=" + std::string(library), "ENTROPY_UNITS=" + std::string(units)});
    words.insert(words.end(), {"quickshell", "-n", "-p", folder});
    List around = quiet;
    around.push_back("ENTROPY_PATH=" + root);
    std::error_code error;
    const std::string picture = state("current/background");
    around.push_back("ENTROPY_STARTUP_BACKGROUND=" + (is_link(picture) || exists(picture) ? real_path(picture) : std::string()));
    around.push_back("MALLOC_CONF=" + or_else("MALLOC_CONF", "narenas:2,tcache_max:4096,background_thread:true,dirty_decay_ms:1000,muzzy_decay_ms:0,thp:never"));
    return begin(std::move(words), around);
}

// A file that does not load takes only its own parts along, the lock screen or the password prompt maybe, and the shell goes on
// without them. The plain shell is better than that.
bool maimed(pid_t shell) {
    const auto found = run({.words = {"journalctl", "-q", "-b", "-n1", "-t", std::string(log_name), "_PID=" + std::to_string(shell), "--grep", R"(load failed for entropy\.|Type [A-Za-z]+ unavailable)"}, .time = 10s, .answer = true});
    return found && !found->code && !trim(std::string_view(found->text)).empty();
}

// Hyprland may miss a question while it sets up a monitor, and that is when the shell dies.
bool hyprland_there() {
    for (int i = 0; i < 3; ++i) {
        if (i) std::this_thread::sleep_for(500ms);
        if (hyprland_ask("j/monitors", 2000ms)) return true;
    }
    return false;
}

// Once the plain shell can show notices, one that says why the desktop looks like this.
bool told_plain() {
    if (!notices_ready()) return false;
    (void)finish({"notify-send", "-a", "Entropy", "The desktop is running without its own look", "The restyled shell did not load as a whole. This says why: journalctl --user -t entropy-shell -b"}, 5s, true);
    return true;
}

// The cover over the start, up until the shell has loaded: a second small Quickshell, and only where entropy-cover, which does this in
// the picture of the start-up log, is not there. Only for a session's first shell.
void cover_start(const std::string &root) {
    if (!program("/usr/lib/entropy/boot/entropy-cover").empty()) return;
    const std::string mark = state("background-intro.session-id");
    const std::string marked = text_of(mark, 4096);
    if (is_file(mark) && trim(std::string_view(marked)) == or_else("ENTROPY_SESSION_ID", environment("HYPRLAND_INSTANCE_SIGNATURE"))) return;
    if (auto cover = begin({"systemd-cat", "-t", "entropy-startup-cover", "--", "quickshell", "-n", "-p", root + "/shell/startup-cover.qml"}, quiet); !cover) journal(log_name, cover.error().text);
}

}

int launch_shell(Words) {
    const std::string usual = usual_root(), plain_folder(plain_shell);
    const bool have_plain = is_file(plain_folder + "/shell.qml") && usual + "/shell" != plain_folder;
    const Signals signals{SIGHUP, SIGINT, SIGTERM};
    cover_start(usual);
    lead_back(usual);

    std::string root = usual, folder = usual + "/shell";
    bool plain = false;
    int attempts = 0, to_tell = 0;      // how many seconds more the notice waits for a shell that shows it
    auto window = std::chrono::steady_clock::now();
    for (;;) {
        if (signals.came(Deadline(0ms))) return 0;
        const bool apart = root != usual;       // with a folder of links, and so a socket, of its own
        if (apart) lead_to_plain(usual);
        auto shell = start_shell(root, folder, plain);
        if (!shell) journal(log_name, shell.error().text);

        int code = 127;
        bool broken = false;
        if (shell) {
            Deadline look(8s);
            bool looked = plain || !have_plain, stopped = false;
            for (;;) {
                std::array<pollfd, 2> ends{pollfd{shell->fd(), POLLIN, 0}, pollfd{signals.get(), POLLIN, 0}};
                const int n = ::poll(ends.data(), ends.size(), !looked ? look.left() : to_tell ? 1000 : -1);
                if (n < 0 && errno != EINTR) break;
                if (n > 0 && ends[0].revents) break;
                if (n > 0 && ends[1].revents) { stopped = true; break; }
                if (n == 0 && looked && to_tell) to_tell = told_plain() ? 0 : to_tell - 1;
                else if (n == 0 && !looked && look.over()) {
                    looked = true;
                    broken = maimed(shell->number());
                    if (broken) break;
                }
            }
            if (stopped || broken) {
                shell->send(SIGTERM);
                // One that hangs would leave the session without a shell for good.
                if (!shell->ended(Deadline(10s))) shell->send(SIGKILL);
            }
            code = shell->code();
            if (apart) lead_back(usual);
            if (stopped) return 0;
        }
        if (!broken && code == 0) return 0;
        // The session is going: to start the shell again would only use up the attempts.
        if (!hyprland_there()) return 0;

        const auto now = std::chrono::steady_clock::now();
        if (broken || now - window > 60s) attempts = broken ? 3 : 0, window = now;
        if (++attempts > 2 && !plain && have_plain) {
            journal(log_name, "The restyled shell does not load as a whole; going on with the plain one from " + plain_folder + ".");
            auto links = make_plain_root(usual);
            if (!links) journal(log_name, links.error().text);
            // Without them it comes all the same, only its panels do not.
            root = links ? *links : usual, folder = links ? *links + "/shell" : plain_folder;
            plain = true, attempts = 0, to_tell = 60;
            continue;
        }
        if (attempts > 5) {
            journal(log_name, "Giving up on the Entropy shell after " + std::to_string(attempts) + " relaunches in under a minute.");
            return 1;
        }
        journal(log_name, "Entropy shell exited with status " + std::to_string(broken ? 1 : code) + "; relaunching.");
        if (signals.came(Deadline(1s))) return 0;
    }
}

}
