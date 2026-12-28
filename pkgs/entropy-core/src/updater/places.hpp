// Author: etonedemid
// Where the updater's files are, the programs it starts, and the few things it asks the kernel.
#pragma once
#include "contract.hpp"
#include <entropy/files.hpp>
#include <entropy/lock.hpp>
#include <entropy/run.hpp>
#include <ctime>
#include <thread>

namespace updater {

using std::chrono::milliseconds;
using std::chrono::seconds;

// A test puts another program in the place of NAME with ENTROPY_CMD_NAME=/path.
inline std::string tool(std::string_view name, std::string_view path = {}) {
    std::string key = "ENTROPY_CMD_";
    for (char c : name) key += c == '-' ? '_' : to_upper(c);
    std::string other = environment(key.c_str());
    return !other.empty() ? other : std::string(path.empty() ? name : path);
}

struct Places {
    std::string session, folder, home, window, words, serving, order, person, found, dialog;       // in the session
    std::string kept, finished, log;                                                                // at home
    std::string root, stop, last;                                                                   // root's. LAST outlives a restart
    Places() {
        session = environment("XDG_RUNTIME_DIR");
        if (session.empty()) session = "/run/user/" + std::to_string(::getuid());
        const std::string own = session + "/entropy";
        window = own + "/update.json", folder = own + "/updater";
        words = folder + "/words.lock", serving = folder + "/serving.lock", order = folder + "/order", person = folder + "/person.json", found = folder + "/found.json", dialog = folder + "/dialog.log";
        home = environment("HOME") + "/.local/state/entropy/updater";
        kept = home + "/last.json", finished = home + "/finished", log = home + "/log";
        std::string run = environment("ENTROPY_RUN");
        if (run.empty()) run = "/run/entropy";
        root = run + "/update.json", stop = run + "/update.stop", last = "/var/lib/entropy/update/run.json";
    }
    [[nodiscard]] Result<> make() const {
        if (auto done = make_folders(folder); !done) return done;
        return make_folders(home);
    }
};

inline long now() { return static_cast<long>(std::time(nullptr)); }
inline std::string boot() { std::string id = text_of("/proc/sys/kernel/random/boot_id", 100); return std::string(trim(std::string_view(id))); }
// Did this part run since the computer started? Its name begins with that start's (report.py).
inline bool of_this_start(const Part &p) { return p.run.starts_with(boot().substr(0, 8)); }

// The fields of /proc/PID/stat behind the name: 0 is the state, 1 the parent, 19 when it began.
inline std::vector<std::string> stat_of(long pid) {
    const std::string all = text_of("/proc/" + std::to_string(pid) + "/stat", 4096);
    std::string_view rest = all;
    rest.remove_prefix(std::min(rest.size(), rest.rfind(')') + 1));
    std::vector<std::string> out;
    for (std::string_view w : entropy::words(rest)) out.emplace_back(w);
    return out;
}
// Is this very process still there? A number is given to another one some day, but not with the same beginning.
inline bool alive(long pid, long born) {
    if (pid <= 1 || born <= 0) return false;
    const auto f = stat_of(pid);
    return f.size() > 19 && f.at(0) != "Z" && f.at(0) != "X" && number<long>(f.at(19)) == born;
}
inline bool alive(const Part &p) { return alive(p.pid, p.born); }
inline bool goes_on(const std::optional<Part> &p) { return p && p->running() && alive(*p); }

// A report may end and its process with it between our two looks: only one that still says "running" then was cut off.
inline std::optional<Part> part_in(const std::string &path) {
    auto read = [&] { return Part::of(text_of(path, 8U << 20U)); };
    auto p = read();
    if (p && p->running() && !alive(*p)) p = read();
    return p;
}
// Root's part, or after a restart the last one that ended well: what follows it may still have to be done.
inline std::optional<Part> roots_part(const Places &at) {
    if (auto p = part_in(at.root)) return p;
    auto p = part_in(at.last);
    return p && p->state == "done" ? p : std::nullopt;
}

// The pkexec programs that wait for the password, of what the updater started: all of that stays in its unit's group. Once one has
// its answer it becomes the program it was asked for.
inline std::vector<long> dialogs() {
    const std::string ours = text_of("/proc/self/cgroup", 4096);
    std::vector<long> out;
    for (const Entry &e : entries(std::string("/proc")))
        if (const auto pid = number<long>(e.name))
            if (const std::string name = text_of("/proc/" + e.name + "/comm", 64); first_line(name) == "pkexec" && text_of("/proc/" + e.name + "/cgroup", 4096) == ours) out.push_back(*pid);
    return out;
}
inline void send(long pid, int what) {
    if (const Fd handle(static_cast<int>(::syscall(SYS_pidfd_open, static_cast<pid_t>(pid), 0U))); handle) ::pidfd_send_signal(handle.get(), what, nullptr, 0);
}

// Is this version of a package in? pacman writes the description last, so an entry without one was cut off.
inline bool installed(const std::string &name, const std::string &version) {
    const auto what = status("/var/lib/pacman/local/" + name + "-" + version + "/desc");
    return what && what->st_size > 0;
}
// When pacman's list of what is installed changed last. It only goes back when the system does.
inline long packages_changed() {
    const auto what = status(std::string("/var/lib/pacman/local"));
    return what ? static_cast<long>(what->st_mtim.tv_sec) * 1000 + what->st_mtim.tv_nsec / 1'000'000 : 0;
}

// What the last upgrade left to do, by the notes update.py keeps until it is done: packages first, then the start-up images. With it
// the checkpoint from before.
inline void show_owed(Shown &shown) {
    const std::string notes = "/var/lib/entropy/update/", note = text_of(notes + "install", 1U << 20U);
    const auto cut = Json::parse(note);
    const bool in = cut && flag_in(*cut, "in");
    if (const auto last = in ? part_in(notes + "run.json") : std::nullopt; last && last->run == text_in(*cut, "run", 100)) return;      // it did get to its end
    if (cut && (*cut)["later"].type == Json::Object && (*cut)["names"].type != Json::Array) shown.error = Wrong{"part of an earlier update is still missing", "update tries it again", "install"};
    else if (exists(notes + "install") && !(in && exists(notes + "images"))) shown.error = Wrong{"the last update was cut off while it installed", "update finishes it", "install"};
    else if (exists(notes + "images")) shown.error = Wrong{"the start-up images of the last update are missing. Do not restart yet", "update builds them", "images"};
    else return;
    if (cut) shown.checkpoint = text_in(*cut, "checkpoint", 40);
}
inline bool owes() { Shown s; show_owed(s); return s.error.has_value(); }

inline void complain(const Error &e) { (void)write_all(2, "entropy-updater: " + e.text + "\n", "it"); }

inline constexpr milliseconds turn{250};
// The window's file is written no more often than once in a turn, whoever does it.
inline Result<> write_window(const Places &at, const std::string &text) {
    using std::chrono::system_clock;
    if (const auto what = status(at.window)) {
        const auto then = system_clock::from_time_t(what->st_mtim.tv_sec) + std::chrono::duration_cast<system_clock::duration>(std::chrono::nanoseconds(what->st_mtim.tv_nsec));
        const auto left = std::chrono::duration_cast<milliseconds>(then + turn - system_clock::now()) + milliseconds(1);
        if (left > milliseconds(0) && left <= turn + milliseconds(1)) std::this_thread::sleep_for(left);
    }
    return write_file(at.window, text);
}

// What outlives the login: the last look's list, and how the last update ended.
inline void keep(const Places &at, const Shown &shown) {
    auto as_shown = Json::parse(shown.text());
    if (!as_shown) return;
    Json out = Json::object();
    out.set("boot", boot()), out.set("packages", packages_changed()), out.set("shown", *std::move(as_shown));
    if (auto done = write_file(at.kept, out.dump(false, true) + '\n'); !done) complain(done.error());
}

inline bool serves(const Places &at) { return !Lock::take(at.serving, Deadline(milliseconds(0))); }

}
