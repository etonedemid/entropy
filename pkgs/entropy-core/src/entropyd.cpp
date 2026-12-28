// Author: etonedemid
// entropyd, the Entropy warden: keeps gpu.json and agents.json current and makes room for games.
//
// Besides running, it answers `entropy gpu` and `entropy status`, whether or not the service is up:
//   entropyd gpu --json [--last]   the card now (--last: what the running warden wrote, if it runs)
//   entropyd free --json [ID...]   ask holders to let go of the card
//   entropyd restore --json [ID...]
#include "warden.hpp"
#include <cmath>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <linux/cn_proc.h>
#include <linux/connector.h>
#include <linux/netlink.h>
#include <link.h>
#include <span>
#include <sys/epoll.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <thread>

namespace {

const char *const USAGE =
    "entropyd, the Entropy warden: keeps gpu.json and agents.json current and makes room for games.\n"
    "\n"
    "  entropyd             run (the user service does this)\n"
    "  entropyd --restore   give background work its normal priority and the agents their memory back, and exit\n"
    "\n"
    "It sleeps until something happens: a hook writes a file, a window opens, a watched process ends, programs\n"
    "stand still for want of memory, or the next look at the card is due (2 s while the card is in use or\n"
    "someone reads, else 10 s).\n";

constexpr double FAST = 2, NEVER = INFINITY;
constexpr double READER_HOLD = 30;      // a touch of gpu.want keeps the fast pace this long
constexpr double NO_CARD = 60;          // how often a card that does not answer is asked again

// The kernel's news of started programs, so that nothing has to walk /proc while nothing starts.
class Programs {
public:
    // Without it (an old kernel, or a made-up /proc) the warden looks now and then instead.
    void open() {
        if (getenv("ENTROPY_PROC")) return;
        sock.reset(socket(PF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_CONNECTOR));
        if (!sock) return;
        sockaddr_nl address{};
        address.nl_family = AF_NETLINK;
        address.nl_groups = CN_IDX_PROC;
        if (bind(sock.get(), reinterpret_cast<const sockaddr *>(&address), sizeof address) || !say(PROC_CN_MCAST_LISTEN)) close();
    }
    void close() {
        if (!sock) return;
        say(PROC_CN_MCAST_IGNORE);
        sock.reset();
    }
    int fd() const { return sock.get(); }
    // Empty the socket: what started a program since the last time.
    Fresh drain() {
        Fresh news{.all = false, .pids = {}};
        for (;;) {
            std::array<std::byte, 1024> data;
            const ssize_t n = recv(sock.get(), data.data(), data.size(), 0);
            if (n < 0 && errno == ENOBUFS) { news.all = true; continue; }     // too many to keep: nobody knows which
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return news;
            const auto event = std::span(data).first(static_cast<size_t>(n));
            const size_t at = NLMSG_HDRLEN + sizeof(cn_msg);
            decltype(proc_event::what) what{};
            decltype(proc_event{}.event_data.exec) started{};
            constexpr size_t which = offsetof(proc_event, event_data);
            if (event.size() < at + which + sizeof started) continue;
            memcpy(&what, event.subspan(at + offsetof(proc_event, what), sizeof what).data(), sizeof what);
            memcpy(&started, event.subspan(at + which, sizeof started).data(), sizeof started);
            if (what == PROC_EVENT_EXEC) news.add({.all = false, .pids = {started.process_tgid}});
        }
    }
private:
    bool say(proc_cn_mcast_op op) {
        // Headers and what is asked, one behind the other as the kernel wants them; cn_msg ends in a field without a size, so it is
        // laid in by hand.
        const proc_input what{op, PROC_EVENT_EXEC};   // only these: the kernel filters the rest out
        nlmsghdr header{};
        cn_msg message{};
        message.id = {CN_IDX_PROC, CN_VAL_PROC};
        message.len = sizeof what;
        constexpr size_t inner = NLMSG_HDRLEN, end = inner + sizeof message + sizeof what;
        header.nlmsg_len = end;
        header.nlmsg_type = NLMSG_DONE;
        std::array<std::byte, end> data{};
        const auto put = [&](size_t at, const auto &part) { memcpy(std::span(data).subspan(at, sizeof part).data(), &part, sizeof part); };
        put(0, header);
        put(inner, message);
        put(inner + sizeof message, what);
        return send(sock.get(), data.data(), data.size(), 0) == static_cast<ssize_t>(data.size());
    }
    Fd sock;
};

// Is the change from gpu.json A to B worth waking the readers for?
bool differs(const Json &a, const Json &b) {
    if (a.type == Json::Null) return true;
    for (const char *k : {"present", "name", "total", "limit", "game", "parked"})
        if (!(a[k] == b[k])) return true;
    for (auto [key, step] : {std::pair{"used", 64.0}, {"util", 5.0}, {"temp", 2.0}, {"watts", 10.0}})
        if (std::fabs(a[key].num() - b[key].num()) >= step) return true;
    std::map<string, const Json *> before, after;
    for (const Json &h : a["holders"].items) before[h["id"].str()] = &h;
    for (const Json &h : b["holders"].items) after[h["id"].str()] = &h;
    if (before.size() != after.size()) return true;
    for (auto &[id, h] : after) {
        auto old = before.find(id);
        if (old == before.end()) return true;
        const Json &o = *old->second;
        if (std::fabs(o["mib"].num() - (*h)["mib"].num()) >= 64 || !(o["pids"] == (*h)["pids"]) ||
            !(o["freeable"] == (*h)["freeable"]) || !(o["label"] == (*h)["label"]))
            return true;
    }
    return false;
}

class Warden {
public:
    int run();

private:
    enum What : uint64_t { Files, Signal, Window, Exit, Program, Stall };

    // MORE: the pid that ended, or the descriptor that has news.
    void watch(int fd, What what, int pid = 0, uint32_t kind = EPOLLIN) {
        epoll_event e{kind, {.u64 = uint64_t{what} << 32 | static_cast<uint32_t>(pid)}};
        epoll_ctl(poller.get(), EPOLL_CTL_ADD, fd, &e);
    }
    void look();
    void play(const Json &game, const Json &holders);
    void park(const Json &holders);
    void publish();
    void follow();
    void hyprland();
    void files_changed();
    void news(const Fresh &started);
    void catch_up();
    void watch_scopes();

    const double slow = env_seconds("ENTROPY_SLOW", 10);
    const double park_after = env_seconds("ENTROPY_PARK_AFTER", 8);     // a game must last this long to move models out
    Fd poller, files;
    std::map<int, string> folders;  // what the watches in `files` are for
    string fake_name;               // of the file that stands in for the card, if any
    Card card;
    Games games;
    Agents agents;
    Guard guard;
    Programs programs;
    bool muted = false;             // news is in and not yet acted on; nothing more needs hearing
    int scans = 2;                  // walks still owed: one for the news, one for what it settles into
    std::map<int, Fd> watched;      // pid -> pidfd
    Json state, written;            // the newest sample, and what gpu.json says
    double wrote_at = -1e18, active_until = -1e18, lowered_at = -1e18, scanned_at = -1e18;
    double due_gpu = 0, due_scan = 0, due_agents = 0, due_write = NEVER, due_strays = 0, due_guard = 0;
    std::optional<double> parked_for_game;
    string manager;                 // the user manager's own folder
    string scopes;                  // the folder of the programs' scopes, while the kernel tells what comes into it
    bool playing = false, walk = true, write_failed = false;
};

// ---- games ------------------------------------------------------------------------------------------------

void Warden::play(const Json &game, const Json &holders) {
    if (game["running"].truthy()) {
        if (monotonic() - lowered_at >= slow) {     // builds may start during a game
            if (priorities::apply(games.pids)) lowered_at = monotonic();
        }
        const double since = game["since"].num();
        if (parked_for_game != since && wall() - since >= park_after) {
            parked_for_game = since;
            park(holders);
        }
    } else {
        parked_for_game.reset();
        lowered_at = -1e18;
        priorities::restore();
        unpark_game();          // after a game nothing needs starting: parked models load when next used
    }
}

// Move loaded models out of the game's way. Asking them takes up to 20 s each when they do not answer, and nobody would look at the
// memory while the game loads: a program of its own does it.
void Warden::park(const Json &holders) {
    if (!real_actions()) return;
    vector<string> ask = {"/proc/self/exe", "--park"};
    for (const Json &h : holders.items)
        if (h["freeable"].truthy() && h["kind"].text == "model" && h["mib"].integer() >= MODEL_LOADED_MIB) ask.push_back(h["id"].str());
    if (ask.size() > 2) send_off(ask, true);
}

// That program. What a guard of the person's own looks after stays.
void park_now(vector<string> ids) {
    if (in(ids, string("qwen")) && !mine().guard.empty() && systemctl({"is-active", mine().guard}).code == 0) std::erase(ids, "qwen");
    if (ids.empty()) return;
    Card card;
    try {
        const Json freed = free_holders(card, ids, "game", false);
        for (const Json &r : freed["results"].items)
            printf("game: asked %s to let go: %s\n", r["label"].str().c_str(), r["ok"].truthy() ? "ok" : r["message"].str().c_str());
    } catch (const Unknown &) {
        // it left by itself in the meantime
    }
    // The game may be over by now, and the warden has forgotten what was parked for it. It writes a change down within 2 s.
    const auto over = [] { return !read_json(runtime("gpu.json"), Json::object())["game"]["running"].truthy(); };
    if (!over()) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    if (over()) unpark_game();
}

// ---- the card ---------------------------------------------------------------------------------------------

void Warden::look() {
    due_gpu = monotonic() + slow;       // should this look fail
    catch_up();
    Json now_state = sample(card);
    Json game = games.check(now_state["holders"], walk);
    walk = false;
    if (fake_path() && now_state["game"]["running"].truthy()) game = now_state["game"];
    now_state.set("game", game);
    const bool running = game["running"].truthy();
    if (running != playing) due_guard = 0;      // room for a game at once
    if (running || playing) play(game, now_state["holders"]);
    playing = running;
    now_state.set("parked", parked_ids(now_state));
    const double now = monotonic();
    if (state.type != Json::Null && std::fabs(now_state["used"].num() - state["used"].num()) >= 64) active_until = std::max(active_until, now + 10);
    state = now_state;
    const bool busy = now < active_until || running || state["util"].num() >= 10;
    // Nothing to ask while there is no card: news, windows and files bring the next look.
    const bool absent = programs.fd() >= 0 && !fake_path() && !state["present"].truthy();
    due_gpu = now + (running && lowered_at < 0 ? 0 : busy ? FAST : absent ? NO_CARD : slow);
    if (programs.fd() >= 0 && games.stale) due_gpu = std::min(due_gpu, std::max(now + 0.5, games.next_walk()));
}

// gpu.json, only for a change that matters and at most once every 2 s.
void Warden::publish() {
    due_write = NEVER;
    if (state.type == Json::Null || !differs(written, state)) return;
    const double now = monotonic();
    if (now - wrote_at < FAST) {
        due_write = wrote_at + FAST;
        return;
    }
    Json file = state;
    file.set("updated", wall_seconds());
    wrote_at = now;
    if (write_json(runtime("gpu.json"), file)) {
        written = state;
        write_failed = false;
    } else {
        if (!write_failed) fprintf(stderr, "cannot write %s: %s\n", runtime("gpu.json").c_str(), strerror(errno));
        write_failed = true;
        due_write = now + FAST;
    }
}

// ---- the loop ---------------------------------------------------------------------------------------------

// Hear at once when an agent or a game ends.
void Warden::follow() {
    std::set<int> wanted = games.pids;
    if (agents.written.type != Json::Null)
        for (const Json &s : agents.written.items) wanted.insert(pid_of(s["pid"]));
    std::erase_if(watched, [&](const auto &w) { return !wanted.contains(w.first); });      // closing takes it out of the poller
    for (int pid : wanted) {
        if (watched.contains(pid)) continue;
        Fd fd(static_cast<int>(syscall(SYS_pidfd_open, pid, 0)));
        if (!fd) continue;
        watch(fd.get(), Exit, pid);
        watched[pid] = std::move(fd);
    }
}

void Warden::hyprland() {
    if (games.hypr.fd() >= 0 || games.hypr.connect() < 0) return;
    watch(games.hypr.fd(), Window);
    due_gpu = 0;
}

// Programs started somewhere: look at them, but no sooner than the usual pace.
void Warden::news(const Fresh &started) {
    const double now = monotonic();
    scans = 2;
    games.stale = true;
    games.news.add(started);
    agents.news.add(started);
    due_scan = std::min(due_scan, std::max(now + 0.5, scanned_at + slow));
    if (scopes.empty()) due_strays = std::min(due_strays, now + 1);
    due_gpu = std::min(due_gpu, std::max(now + 0.5, games.next_walk()));
}

// Before any walk: what started until now is looked at in it, later starts are heard again.
void Warden::catch_up() {
    if (programs.fd() < 0) return;
    if (const Fresh started = programs.drain(); started.any()) news(started);
    if (std::exchange(muted, false)) watch(programs.fd(), Program);
}

// A program that puts itself into a scope of its own makes a folder there.
void Warden::watch_scopes() {
    const string top = Agents::scopes();
    const auto add = [&](const string &folder) {
        const int w = inotify_add_watch(files.get(), folder.c_str(), IN_CREATE | IN_ONLYDIR);
        if (w >= 0) folders[w] = folder;
        return w >= 0;
    };
    if (!add(top)) return;
    scopes = top;
    for (const string &name : list_dir(top))
        if (name.starts_with("app-") && name.ends_with(".slice")) add(top + "/" + name);
}

// Something happened in one of the folders.
void Warden::files_changed() {
    alignas(inotify_event) std::array<char, 1 << 16> data;
    const ssize_t n = read(files.get(), data.data(), data.size());
    const double now = monotonic();
    for (std::string_view left(data.data(), static_cast<size_t>(std::max<ssize_t>(n, 0))); left.size() >= sizeof(inotify_event);) {
        inotify_event event;
        memcpy(&event, left.data(), sizeof event);
        left.remove_prefix(sizeof event);
        const std::string_view told = left.substr(0, event.len);
        left.remove_prefix(told.size());
        if (event.mask & IN_Q_OVERFLOW) {       // more than the kernel keeps: nobody knows what was in the rest
            due_agents = due_gpu = due_strays = now;
            continue;
        }
        if (event.mask & IN_IGNORED) {          // the folder has gone
            folders.erase(event.wd);
            continue;
        }
        const auto found = folders.find(event.wd);
        const string folder = found == folders.end() ? "" : found->second;
        const string name(told.substr(0, told.find('\0')));
        if (!scopes.empty() && folder.starts_with(scopes)) {
            if (name == AGENTS_SLICE) due_guard = std::min(due_guard, now + 0.1);
            if (name.starts_with("app-") && name.ends_with(".slice")) watch_scopes();
            if (name.starts_with("app-") || name.starts_with("run-")) due_strays = std::min(due_strays, now + 0.1);      // systemd moves the program in now
            continue;
        }
        if (!manager.empty() && folder == manager) {
            // It makes the folders of its generators anew each time. Where a file of the owner's names a limit, ours is gone after it.
            if (name.starts_with("generator")) guard.rereads(now), due_guard = std::min(due_guard, now + 0.1);
            continue;
        }
        if (folder == agents.dir) {
            if (!name.starts_with(".")) due_agents = now;
        } else if (folder == runtime() && name == "gpu.want") {
            active_until = now + READER_HOLD;
            due_gpu = now;
        } else if ((folder == runtime() && name == "parked.json") || (!fake_name.empty() && name == fake_name && folder != runtime()))
            due_gpu = now;
    }
}

// The kernel throws the pages of programs out first when memory gets short, and the warden would read its own from the disk again just when
// it is needed. What it has used of itself and its libraries stays: some 2 MB. That is all a user may lock (8 MB) allows; more is no fault.
void stay_in_memory() {
    dl_iterate_phdr([](dl_phdr_info *object, size_t, void *) {
        for (const auto &part : std::span(object->dlpi_phdr, object->dlpi_phnum))
            if (part.p_type == PT_LOAD) (void)mlock2(reinterpret_cast<const void *>(object->dlpi_addr + part.p_vaddr), part.p_memsz, MLOCK_ONFAULT);
        return 0;
    }, nullptr);
}

int Warden::run() {
    poller.reset(epoll_create1(EPOLL_CLOEXEC));
    files.reset(inotify_init1(IN_NONBLOCK | IN_CLOEXEC));
    sigset_t stops;
    sigemptyset(&stops);
    sigaddset(&stops, SIGTERM);
    sigaddset(&stops, SIGINT);
    sigprocmask(SIG_BLOCK, &stops, nullptr);
    const Fd signals(signalfd(-1, &stops, SFD_CLOEXEC | SFD_NONBLOCK));
    if (!poller || !signals || !files) {
        fprintf(stderr, "cannot listen for events: %s\n", strerror(errno));
        return 1;
    }

    string fake_folder;
    if (const char *fake = fake_path()) {
        std::error_code gone;
        const string whole = std::filesystem::absolute(fake, gone).string();
        fake_folder = whole.substr(0, std::max<size_t>(1, whole.rfind('/')));
        fake_name = base(whole);
    }
    for (const string &path : {runtime(), agents.dir, fake_folder}) {
        if (path.empty()) continue;
        const int w = inotify_add_watch(files.get(), path.c_str(), IN_ATTRIB | IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE | IN_DELETE);
        if (w >= 0) folders[w] = path;
    }
    manager = runtime_base() + "/systemd";
    if (const int w = inotify_add_watch(files.get(), manager.c_str(), IN_CREATE | IN_ONLYDIR); w >= 0) folders[w] = manager;
    watch(files.get(), Files);
    watch(signals.get(), Signal);
    watch_scopes();
    guard.pace = slow;
    guard.hear = [this](int fd) { watch(fd, Stall, fd, EPOLLPRI); };
    programs.open();
    if (programs.fd() >= 0) watch(programs.fd(), Program);
    games.follows_events = programs.fd() >= 0;
    try {
        priorities::restore();      // left over if the last run died in a game
        unpark_game();
    } catch (const Failed &e) {
        fprintf(stderr, "%s\n", e.what());
    }

    for (bool stop = false; !stop;) {
        try {
            double now = monotonic();
            // Together with the look at the card where that is near, always while a game runs, and once a minute when nobody would tell us
            // that the group is there. It comes before the rest, which reads files of every program: what has just started and brought that
            // about may fill the memory meanwhile.
            const auto room_due = [&](bool near) { return now >= due_guard - (near ? 3 : 0) || (near && playing); };
            const auto keep_room = [&] {
                due_guard = now + slow;         // should this look fail
                const double after = guard.look(agents, games);
                due_guard = now + (scopes.empty() ? std::min(after, 60.0) : after);
            };
            const bool first = scanned_at > 0 && room_due(now >= due_gpu);
            if (first) keep_room();
            if (now >= due_scan) {
                catch_up();
                hyprland();
                agents.news.all |= programs.fd() < 0;
                agents.scan();
                scanned_at = now;
                due_scan = programs.fd() >= 0 && --scans <= 0 ? NEVER : now + slow;
                due_agents = std::min(due_agents, now);
                due_strays = now;
            }
            const bool awake = now >= due_gpu;
            if (awake) look();
            if (now >= due_agents) {
                agents.sample();
                agents.publish();
                const double every = agents.interval();
                due_agents = every > 0 ? now + every : NEVER;
            }
            // Without news of new scopes, every second while programs start.
            if (now >= due_strays) due_strays = agents.take_back() || (muted && scopes.empty()) ? now + 1 : NEVER;
            now = monotonic();
            if (first ? now >= due_guard : room_due(awake)) keep_room();        // a game has begun or ended, or it took long
            publish();
            follow();
        } catch (const std::exception &e) {
            fprintf(stderr, "%s\n", e.what());
        }
        reap();

        const double due = std::min({due_gpu, due_scan, due_agents, due_write, due_strays, due_guard});
        const int timeout = std::isinf(due) ? -1 : static_cast<int>(std::ceil(std::clamp(due - monotonic(), 0.05, 1e6) * 1000));
        std::array<epoll_event, 16> ready;
        const int count = epoll_wait(poller.get(), ready.data(), static_cast<int>(ready.size()), timeout);
        for (const epoll_event &event : std::span(ready).first(static_cast<size_t>(std::max(count, 0)))) {
            const auto what = static_cast<What>(event.data.u64 >> 32);
            const int pid = static_cast<int>(event.data.u64 & 0xffffffff);
            const double now = monotonic();
            if (what == Exit) {
                watched.erase(pid);
                due_agents = due_gpu = now;
            } else if (what == Window) {
                const auto changed = games.hypr.events();
                if (!changed) games.hypr.close();
                else if (*changed) {
                    walk = true;
                    due_gpu = std::min(due_gpu, now + 0.3);
                }
            } else if (what == Program) {
                if (const Fresh started = programs.drain(); started.any()) {
                    news(started);
                    epoll_ctl(poller.get(), EPOLL_CTL_DEL, programs.fd(), nullptr);
                    muted = true;
                }
            } else if (what == Stall) {
                guard.heard(pid, event.events & (EPOLLERR | EPOLLHUP));
                due_guard = now;
            } else if (what == Files) files_changed();
            else {
                signalfd_siginfo info;
                if (read(signals.get(), &info, sizeof info) == sizeof info) stop = true;
            }
        }
    }
    priorities::restore();
    Guard::restore();
    programs.close();
    card.close();
    return 0;
}

// ---- answering the command --------------------------------------------------------------------------------

// What the warden last wrote when it runs, else a look of our own.
Json last_or_current(Card &card) {
    const Json state = read_json(runtime("gpu.json"), Json::object());
    if (state["version"].is_number() && state["version"].num() == 1 && warden_runs()) return shaped(state);
    return current(card);
}

// Prints one JSON object: the answer, or {"error": KIND, "text": ...} for the command to put into words.
int answer(const string &what, vector<string> rest) {
    auto say = [](const Json &j) { printf("%s\n", j.dump(true, true).c_str()); };
    auto fail = [&](const char *kind, const string &text) {
        Json j = Json::object();
        j.set("error", kind);
        j.set("text", text);
        say(j);
        return 1;
    };
    Card card;
    try {
        if (what == "gpu") {
            say(rest == vector<string>{"--last"} ? last_or_current(card) : current(card));
            return 0;
        }
        const Json state = current(card);
        if (what == "restore") say(restore_holders(card, rest, state["game"]["running"].truthy()));
        else if (state["present"].truthy()) say(free_holders(card, rest, "user", true));
        else return fail("nocard", "");
        return 0;
    } catch (const Unknown &e) {
        return fail("unknown", e.what());
    } catch (const OsError &e) {
        return fail("os", strerror(e.err));
    } catch (const std::exception &e) {
        return fail("os", e.what());
    }
}

// The lock that a warden holds until it ends; nothing, with the reason on stderr, when another one has it.
std::optional<Fd> only_one() {
    const string folder = runtime(), path = runtime("entropyd.pid");
    Fd lock;
    if (make_dirs(folder)) lock.reset(open(path.c_str(), O_RDWR | O_APPEND | O_CREAT | O_CLOEXEC, 0666));
    if (lock) {
        bool mine = !flock(lock.get(), LOCK_EX | LOCK_NB);
        // warden_runs() holds it for a moment too.
        for (const Deadline until(0.3); !mine && errno == EWOULDBLOCK && !until.over(); mine = !flock(lock.get(), LOCK_EX | LOCK_NB)) usleep(10000);
        if (mine) {
            if (!ftruncate(lock.get(), 0) && write_all(lock.get(), std::to_string(getpid()))) return lock;
        } else if (errno == EWOULDBLOCK) {
            fprintf(stderr, "entropyd is already running; `systemctl --user status entropyd` shows it.\n");
            return std::nullopt;
        }
    }
    const int err = errno;
    fprintf(stderr, "Cannot use %s: [Errno %d] %s: '%s'. Run it inside a login session.\n", folder.c_str(), err, strerror(err),
            (!lock && !is_dir(folder) ? folder : path).c_str());
    return std::nullopt;
}

}

int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, nullptr, _IOLBF, 0);        // the journal shows each line as it happens
    const vector<string> args(argv + 1, argv + argc);
    try {
        if (args == vector<string>{"--restore"}) {
            priorities::restore();
            Guard::restore();
            return 0;
        }
        if (args.size() >= 2 && args[0] == "--park") {
            park_now(vector<string>(args.begin() + 1, args.end()));
            return 0;
        }
        if (args.size() == 5 && args[0] == "--tell") {
            Guard::inform(args[1], args[2], args[3], args[4] == "short");
            return 0;
        }
        if (args.size() >= 2 && (args[0] == "gpu" || args[0] == "free" || args[0] == "restore") && args[1] == "--json")
            return answer(args[0], vector<string>(args.begin() + 2, args.end()));
        if (!args.empty()) {
            fputs(USAGE, stderr);
            return args[0] == "-h" || args[0] == "--help" ? 0 : 2;
        }
        const auto lock = only_one();
        stay_in_memory();
        return lock ? Warden().run() : 1;
    } catch (const std::exception &e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
