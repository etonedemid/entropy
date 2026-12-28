// Author: etonedemid
// entropy-network-captive-portal: the sign-in page of a network in a browser window of its own, with Tailscale's two
// blockers put aside until the network lets us through.
#include "shared.hpp"
#include "tool.hpp"
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>
#include <sys/file.h>
#include <thread>

namespace entropy::net {
namespace {

const std::string tailscale_socket = "/var/run/tailscale/tailscaled.sock";
const std::string local = "http://local-tailscaled.sock/localapi/v0/";
const std::string glyph = "\ue90f";

struct Portal {
    std::string url, runtime;
    std::string session, profile, window_file, reopen;
    Fd window;
    std::optional<Lock> gate;           // one start or end at a time
    pid_t launcher = 0;
    bool exit_node_paused = false, dns_paused = false;
    std::string paused_profile;

    std::string start_lock() const { return runtime + "/entropy-network-captive-portal.start.lock"; }
    std::string session_file() const { return runtime + "/entropy-network-captive-portal.session"; }
    void hold() {
        if (gate) return;
        auto taken = Lock::take(start_lock(), Deadline(120s));
        if (taken) gate.emplace(std::move(*taken));
    }
    void release() { gate.reset(); }

    static std::optional<Json> curl(std::vector<std::string> more, std::initializer_list<std::string_view> only, bool *went = nullptr) {
        std::vector<std::string> words{"curl", "-fsS", "--unix-socket", tailscale_socket};
        words.insert(words.end(), more.begin(), more.end());
        int code = 0;
        const std::string answer = said(std::move(words), 10s, &code);
        if (went) *went = code == 0;
        return code ? std::nullopt : Json::parse(answer, only);
    }
    static bool call(std::vector<std::string> more) {
        bool went = false;
        (void)curl(std::move(more), {}, &went);
        return went;
    }
    static std::string profile_id() {
        const auto now = curl({local + "profiles/current"}, {"ID"});
        return now ? (*now)["ID"].str() : std::string();
    }
    static bool exit_node(bool on) { return call({"-X", "POST", local + "set-use-exit-node-enabled?enabled=" + (on ? "true" : "false")}); }
    static bool set_dns(bool on) {
        return call({"-X", "PATCH", "-H", "Content-Type: application/json", "-d", std::string("{\"CorpDNS\":") + (on ? "true" : "false") + ",\"CorpDNSSet\":true}", local + "prefs"});
    }
    static void tell(const std::string &title, const std::string &hint = {}, bool critical = false) {
        std::vector<std::string> words{"-g", glyph};
        if (critical) words.insert(words.end(), {"-u", "critical"});
        words.push_back(i18n({"tailscale." + title}));
        if (!hint.empty()) words.push_back(i18n({"tailscale." + hint}));
        notify(std::move(words));
    }

    void pause_tailscale() {
        if (program("tailscale").empty()) return;
        const auto status = Json::parse(said({"tailscale", "status", "--json"}), {"ExitNodeStatus", "BackendState"});
        if (!status) return;
        const Json *node = status->find("ExitNodeStatus");
        if (node && node->type != Json::Null && exit_node(false)) {
            exit_node_paused = true;
            tell("exitNodePaused", "exitNodePausedForSignIn");
        }
        if ((*status)["BackendState"].str() != "Running") return;
        const auto prefs = curl({local + "prefs"}, {"CorpDNS"});
        if (!prefs || !prefs->find("CorpDNS") || prefs->find("CorpDNS")->type != Json::Bool || !(*prefs)["CorpDNS"].truthy()) return;
        paused_profile = profile_id();
        if (!paused_profile.empty() && set_dns(false)) dns_paused = true;
    }
    void resume_tailscale() {
        if (std::exchange(dns_paused, false)) {
            const std::string now = profile_id();
            if (now.empty() || (now == paused_profile && !set_dns(true))) tell("dnsRestoreFailed", "dnsRestoreHint", true);
        }
        if (std::exchange(exit_node_paused, false)) {
            if (exit_node(true)) tell("exitNodeRestored");
            else tell("exitNodeRestoreFailed", "exitNodeRestoreHint", true);
        }
    }

    static bool browser_holds(const std::string &folder) { return code_of({"pgrep", "-f", "--", "--user-data-dir=" + folder}) == 0; }
    static void drop_folders(const std::string &of) {
        if (of.empty()) return;
        ::rmdir((of + "/windows").c_str());
        ::rmdir(of.c_str());
    }

    void open_window(const std::string &folder) {
        const auto pid = launch({.words = {"entropy-launch-webapp", url, "--user-data-dir=" + folder, "--no-proxy-server", "--disable-extensions", "--no-first-run",
                                           "--no-default-browser-check", "--password-store=basic",
                                           "--disable-features=HttpsUpgrades,HttpsFirstBalancedMode,HttpsFirstModeV2,HttpsFirstModeV2ForEngagedSites,HttpsFirstModeV2ForTypicallySecureUsers"},
                                 .quiet = true});
        launcher = pid ? *pid : -1;      // -1: there is none to start, which counts as a browser that failed
    }
    // 0: its window is there. 1: it was closed. 2: the browser failed.
    int window_state() {
        if (launcher < 0) return launcher = 0, 2;
        if (!launcher) return 1;
        const auto code = ended(launcher);
        if (!code) return 0;
        launcher = 0;
        return *code ? 2 : 1;
    }
    bool others_open() const {
        bool open = false;
        for (const Entry &e : entries(session + "/windows", 1000)) {
            const std::string path = session + "/windows/" + e.name;
            const Fd file(open_raw(AT_FDCWD, path, O_RDONLY | O_NONBLOCK));
            if (!file) continue;
            if (!::flock(file.get(), LOCK_EX | LOCK_NB)) ::unlink(path.c_str());
            else open = true;
        }
        return open;
    }
    static std::string first_line(const std::string &path) {
        const std::string text = text_of(path, 4096);
        return text.substr(0, text.find('\n'));
    }

    void close_windows() const {
        std::string host = url.substr(url.find("://") == std::string::npos ? 0 : url.find("://") + 3);
        host = host.substr(0, host.find('/'));
        const std::string prefix = "chrome-" + host + "__";
        const bool sayable = host.find_first_of("\"\\]") == std::string::npos;
        std::vector<long> pids;
        if (launcher > 0) pids.push_back(launcher);
        for (const Entry &e : entries(session + "/windows", 1000))
            if (const auto pid = number<long>(first_line(session + "/windows/" + e.name)); pid && *pid > 0) pids.push_back(*pid);
        std::string pattern = "^";
        for (const char c : prefix)
            if (c == '.') pattern += "[.]";
            else pattern += c;
        // The window may not be there yet when the network is quick.
        bool seen = false;
        for (int i = 0; i < 20 && !stopped; ++i) {
            const auto clients = Json::parse(hyprland_ask("j/clients").value_or("[]"));
            const std::vector<Json> none;
            const auto &list = clients ? clients->items : none;
            const auto has_pid = [&](long pid) { return std::ranges::any_of(list, [&](const Json &c) { return c["pid"].integer() == pid; }); };
            const bool by_class = std::ranges::any_of(list, [&](const Json &c) { return c["class"].str().starts_with(prefix); });
            if (by_class || std::ranges::any_of(pids, has_pid)) {
                seen = true;
                const auto close = [](const std::string &which) { (void)hyprland_ask("/dispatch hl.dsp.window.close({ window = \"" + which + "\" })"); };
                for (const long pid : pids)
                    if (has_pid(pid)) close("pid:" + std::to_string(pid));
                if (by_class && sayable) close("class:" + pattern + ".*$");
            } else if (seen) break;
            pause_for(300ms);
        }
    }

    // True when the network lets us through. EXIT gets a code when the command is to end with it.
    bool wait_until_online(int &exit) {
        const auto fast_until = std::chrono::steady_clock::now() + 300s;
        while (!stopped) {
            if (said({"nmcli", "networking", "connectivity", "check"}, 5s, nullptr, {"LC_ALL=C"}) == "full") return true;
            const int state = window_state();
            if (state) {
                hold();
                if (!others_open()) {
                    ::unlink(session_file().c_str());
                    exit = state == 2 ? 1 : 0;
                    return false;
                }
                release();
            }
            pause_for(std::chrono::steady_clock::now() < fast_until ? 2s : 15s);
        }
        return false;
    }

    void end_first() {
        hold();
        ::unlink(session_file().c_str());
        resume_tailscale();
        if (!profile.empty() && is_folder(profile)) {
            for (int i = 0; i < 20 && browser_holds(profile); ++i) std::this_thread::sleep_for(100ms);
            if (!browser_holds(profile)) (void)remove_tree(profile);      // never while a browser has it open
        }
        drop_folders(session);
    }
    void end_later() {
        hold();
        if (!reopen.empty() && is_folder(reopen) && !browser_holds(reopen)) (void)remove_tree(reopen);
        if (!window_file.empty()) ::unlink(window_file.c_str());
        window.reset();
        if (!session.empty() && is_folder(session) && first_line(session_file()) != session) drop_folders(session);
        release();
    }
    void wait_for_window() {
        while (launcher > 0 && !stopped && window_state() == 0) pause_for(100ms);
    }
    std::string made(const std::string &pattern) const {
        std::string path = runtime + "/" + pattern;
        return ::mkdtemp(path.data()) ? path : std::string();
    }

    int go() {
        hold();
        if (!gate) return complain("entropy-network-captive-portal: cannot lock " + start_lock());
        const Fd watcher(open_raw(AT_FDCWD, runtime + "/entropy-network-captive-portal.lock", O_WRONLY | O_CREAT | O_APPEND));
        if (!watcher) return complain("entropy-network-captive-portal: cannot write in " + runtime);
        catch_stops();
        int code = 0;
        if (!::flock(watcher.get(), LOCK_EX | LOCK_NB)) {
            session = made("entropy-captive-portal.XXXXXX");
            if (session.empty()) return complain("entropy-network-captive-portal: cannot write in " + runtime);
            profile = session + "/profile-main";
            if (!make_folders(session + "/windows") || !make_folders(profile) || !write_file(session_file(), session + "\n")) {
                code = complain("entropy-network-captive-portal: cannot write in " + runtime);
            } else {
                pause_tailscale();
                open_window(profile);
                release();
                if (wait_until_online(code)) {
                    hold();         // new clicks stay out of this session while its windows close
                    close_windows();
                }
            }
            end_first();
        } else {
            session = first_line(session_file());
            if (session.starts_with(runtime + "/entropy-captive-portal.") && is_folder(session)) {
                (void)make_folders(session + "/windows");
                window_file = session + "/windows/" + std::to_string(::getpid());
                reopen = session + "/profile-" + std::to_string(::getpid());
                (void)make_folders(reopen);
                window = Fd(open_raw(AT_FDCWD, window_file, O_WRONLY | O_CREAT | O_TRUNC));
                if (window) ::flock(window.get(), LOCK_EX);
                open_window(reopen);
                if (window) (void)write_all(window, std::to_string(launcher) + "\n", window_file);
                release();
            } else {
                session.clear();
                release();
                reopen = made("entropy-captive-portal-profile.XXXXXX");
                if (reopen.empty()) return complain("entropy-network-captive-portal: cannot write in " + runtime);
                open_window(reopen);
            }
            wait_for_window();
            end_later();
        }
        return stopped ? 128 + static_cast<int>(stopped) : code;
    }
};

}

int captive_portal(const Words &args) {
    if (args.empty() || args.front().empty()) return complain("Usage: entropy-network-captive-portal <url>");
    Portal portal;
    portal.url = args.front();
    portal.runtime = environment("XDG_RUNTIME_DIR");
    if (portal.runtime.empty()) portal.runtime = "/run/user/" + std::to_string(::getuid());
    return portal.go();
}

}
