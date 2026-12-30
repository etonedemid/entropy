// Author: etonedemid
// Notice games, and give builds and background work less of the computer while one runs.
#include "warden.hpp"
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>

namespace {

constexpr double GRACE = 5;     // a game is over when nothing has shown it for this long (launchers hand over, windows reopen)

double look_every() {
    static const double s = env_seconds("ENTROPY_SLOW", 10);
    return s;
}

// A connection to a program on this computer, which does not block; none when nobody listens, or nobody has taken a call for a second.
Fd unix_socket(const string &path) {
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    if (path.size() >= sizeof a.sun_path) return Fd();
    path.copy(a.sun_path, path.size());
    Fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    for (const Deadline until(1); fd && ::connect(fd.get(), reinterpret_cast<const sockaddr *>(&a), sizeof a); usleep(5000))
        if ((errno != EAGAIN && errno != EINTR) || until.over()) fd.reset();
    return fd;
}

// Games the process list alone gives away: Steam's launcher, and Cold Start.
std::map<int, std::optional<string>> launched_games(const std::set<int> &look_at) {
    std::map<int, std::optional<string>> out;
    for (int pid : look_at) {
        auto s = proc::stat(pid);
        if (!s || (s->comm != "reaper" && s->comm != "cold_start" && s->comm != "cold_start.exe")) continue;
        if (!proc::mine(pid)) continue;
        auto args = proc::argv(pid);
        if (s->comm == "reaper") {
            vector<string> ids;
            for (const string &a : args)
                if (a.starts_with("AppId=")) ids.push_back(a.substr(6));
            if (in(args, "SteamLaunch") && !ids.empty()) out[pid] = digits(ids[0]) ? steam_name(ids[0]) : std::nullopt;
        } else if (!dev_run(args, proc::environ_of(pid)))
            out[pid] = "Cold Start";
    }
    return out;
}

string text_of(const Json &window, const char *key) {
    const Json &v = window[key];
    return v.truthy() ? v.str() : "";
}

// Windows that are games.
std::map<int, std::optional<string>> window_games(const Json &windows, const Json &holders) {
    std::unordered_map<long, const Json *> by_pid;
    for (const Json &h : holders.items)
        for (const Json &p : h["pids"].items) by_pid[p.integer()] = &h;
    std::map<int, std::optional<string>> out;
    for (const Json &w : windows.items) {
        const string cls = text_of(w, "class"), title = text_of(w, "title");
        const int pid = pid_of(w["pid"]);
        if (pid < 0) continue;
        string steam;
        if (cls.starts_with("steam_app_")) steam = cls.substr(10, cls.find_first_not_of("0123456789", 10) - 10);
        const string stem = lower(cls).ends_with(".exe") ? cls.substr(0, cls.size() - 4) : "";
        const Json &fullness = w["fullscreen"];
        const bool full = fullness.type == Json::Bool ? fullness.flag : fullness.is_int() && fullness.num() >= 2;
        const Json *h = by_pid.contains(pid) ? by_pid[pid] : nullptr;
        string label;
        if (!steam.empty()) {
            label = steam_name(steam).value_or("");
            if (label.empty()) label = !title.empty() ? title : "Steam game";
        } else if ((!stem.empty() && !wine_part(stem)) || cls == "gamescope")
            label = !title.empty() ? title : !stem.empty() ? stem : "Game";
        else if (full && h && ((*h)["kind"].text == "game" ||
                               ((*h)["kind"].text == "app" && (*h)["mib"].integer() >= 500 && !app_label((*h)["label"].text))))
            label = !title.empty() ? title : (*h)["label"].str();       // a game started by hand, full screen and using the card
        if (!label.empty() && !dev_run(proc::argv(pid), proc::environ_of(pid))) out[pid] = label;
    }
    return out;
}

// ---- priorities -------------------------------------------------------------------------------------------

// Programs whose unit counts as background work. A terminal running one of these yields as a whole.
const std::set<string> WORKERS = {"make", "ninja", "cmake", "meson", "cc1", "cc1plus", "gcc", "g++", "clang", "clang++", "ld", "ld.lld", "mold",
                                  "rustc", "cargo", "go", "gradle", "javac", "dotnet", "msbuild", "emcc", "nvcc", "makepkg", "ffmpeg",
                                  "zstd", "xz", "rsync", "mkarchiso", "mksquashfs", "claude", "codex", "hermes", "opencode", "pi", "qwen",
                                  "llama-server", "llama-cli", "ollama"};
// Programs that are part of playing: their unit is never touched, and neither is the desktop's.
const std::set<string> KEEP = {"pipewire", "pipewire-pulse", "wireplumber", "steam", "steamwebhelper", "gamescope", "Discord",
                               "discord-phoenix", "vesktop", "obs"};
constexpr std::array WEIGHTS = {"CPUWeight", "IOWeight", "AllowedCPUs"};

// [16, 17, 18] -> "16-18"
string cpu_list(const std::set<int> &cpus) {
    vector<std::pair<int, int>> runs;
    for (int c : cpus)
        if (!runs.empty() && c == runs.back().second + 1) runs.back().second = c;
        else runs.push_back({c, c});
    string out;
    for (auto [a, b] : runs) out += (out.empty() ? "" : ",") + std::to_string(a) + (a == b ? "" : "-" + std::to_string(b));
    return out;
}

// A whole number with space around it, the way Python's int() takes one.
std::optional<long> only_number(const string &text) {
    const auto found = words(text, 2);
    return found.size() == 1 ? number<long>(found[0]) : std::nullopt;
}

// The efficiency cores as a CPU list, or "" when the processor has only one kind.
string efficiency_cores() {
    const string sys = env("ENTROPY_CPU_SYS", "/sys/devices");
    if (auto text = read_file(sys + "/cpu_atom/cpus")) {
        size_t a = text->find_first_not_of(" \t\r\n"), b = text->find_last_not_of(" \t\r\n");
        return a == string::npos ? "" : text->substr(a, b - a + 1);
    }
    std::map<int, long> top;
    vector<string> names;
    if (!list_dir(sys + "/system/cpu", names)) return "";
    for (const string &d : names) {
        if (!d.starts_with("cpu") || !digits(d.substr(3))) continue;
        auto text = read_file(sys + "/system/cpu/" + d + "/cpufreq/cpuinfo_max_freq");
        const auto khz = text ? only_number(*text) : std::nullopt;
        if (!khz) return "";
        if (const auto cpu = number<int>(std::string_view(d).substr(3))) top[*cpu] = *khz;
    }
    long most = 0;
    for (auto [c, khz] : top) most = std::max(most, khz);
    std::set<int> slow;
    for (auto [c, khz] : top)
        if (static_cast<double>(khz) < 0.85 * static_cast<double>(most)) slow.insert(c);
    return cpu_list(slow);
}

vector<string> folders(const string &path) {
    vector<string> out;
    const Dir d(opendir(path.c_str()));
    if (!d) return out;
    while (const dirent *e = readdir(d.get())) {
        string name = e->d_name;
        struct ::stat st;
        if (name != "." && name != ".." &&
            (e->d_type == DT_DIR || (e->d_type == DT_UNKNOWN && !lstat((path + "/" + name).c_str(), &st) && S_ISDIR(st.st_mode))))
            out.push_back(name);
    }
    return out;
}

}

void processes_under(const string &path, vector<int> &found) {
    if (auto text = read_file(path + "/cgroup.procs")) {
        vector<int> here;
        bool whole = true;
        for (const std::string_view word : words(*text)) {
            const auto pid = number<int>(word);
            whole = whole && pid;
            here.push_back(pid.value_or(-1));
        }
        if (whole) found.insert(found.end(), here.begin(), here.end());
    }
    for (const string &d : folders(path)) processes_under(path + "/" + d, found);
}

namespace {

using Units = vector<std::pair<string, vector<int>>>;

void units_under(const string &path, const string &name, Units &out) {
    if (name.ends_with(".service") || name.ends_with(".scope")) {
        vector<int> found;
        processes_under(path, found);
        for (auto &u : out)
            if (u.first == name) return void(u.second = found);
        out.push_back({name, found});
        return;
    }
    for (const string &d : folders(path)) units_under(path + "/" + d, d, out);
}

// The person's own apps and background services, with their processes.
Units units() {
    const string uid = std::to_string(getuid());
    const string home = env("ENTROPY_CGROUP", "/sys/fs/cgroup") + "/user.slice/user-" + uid + ".slice/user@" + uid + ".service";
    Units out;
    for (const char *top : {"app.slice", "background.slice"}) units_under(home + "/" + top, top, out);
    return out;
}

bool is_worker(int pid, const string &comm) {
    if (WORKERS.contains(comm)) return true;
    if (comm != "blender" && comm != "Unity") return false;
    for (const string &a : proc::argv(pid))
        if (a == "-b" || a == "--background" || a == "-batchmode") return true;
    return false;
}

string throttled() { return runtime("throttled.json"); }
Json saved_weights() { return read_json(throttled(), Json::object()); }

bool keep_weights(const Json &saved) {
    if (write_json(throttled(), saved)) return true;
    fprintf(stderr, "cannot write %s: %s\n", throttled().c_str(), strerror(errno));
    return false;
}

int set_unit(const string &unit, const Json &values) {
    vector<string> args = {"set-property", "--runtime", unit};
    for (size_t i = 0; i < values.keys.size(); i++) args.push_back(values.keys[i] + "=" + values.items[i].str());
    return systemctl(args).code;
}

bool meets(const std::set<int> &keep, const vector<int> &found) {
    return std::any_of(found.begin(), found.end(), [&](int p) { return keep.contains(p); });
}

}

// ---- the sockets ------------------------------------------------------------------------------------------

int Hypr::connect() {
    if (sock) return sock.get();
    const string root = runtime_base() + "/hypr";
    vector<std::pair<std::pair<time_t, long>, string>> instances;
    for (const string &name : list_dir(root)) {
        struct ::stat st;
        const string path = root + "/" + name;
        if (!::stat(path.c_str(), &st) && S_ISDIR(st.st_mode))
            instances.push_back({{st.st_mtim.tv_sec, st.st_mtim.tv_nsec}, path});
    }
    std::stable_sort(instances.begin(), instances.end(), [](auto &a, auto &b) { return a.first > b.first; });
    for (auto &[_, path] : instances) {
        sock = unix_socket(path + "/.socket2.sock");
        if (!sock) continue;        // left behind by a compositor that has gone
        dir = path, buffer.clear();
        return sock.get();
    }
    return -1;
}

std::optional<bool> Hypr::events() {
    std::array<char, 1 << 16> data;
    const ssize_t n = recv(sock.get(), data.data(), data.size(), 0);
    if (n < 0 && (errno == EAGAIN || errno == EINTR)) return false;
    if (n <= 0) return std::nullopt;
    buffer.append(data.data(), static_cast<size_t>(n));
    bool window = false;
    size_t at = 0;
    for (size_t end; (end = buffer.find('\n', at)) != string::npos; at = end + 1) {
        std::string_view line = std::string_view(buffer).substr(at, end - at);
        std::string_view name = line.substr(0, line.find(">>"));
        window |= name == "openwindow" || name == "closewindow" || name == "fullscreen";
    }
    buffer.erase(0, at);
    if (buffer.size() > 1 << 20) buffer.clear();
    return window;
}

Json Hypr::windows() const {
    Json out = Json::array();
    if (!sock) return out;
    const Fd fd = unix_socket(dir + "/.socket.sock");
    if (!fd) return out;
    const Deadline until(1);
    constexpr std::string_view question = "j/clients";
    if (send(fd.get(), question.data(), question.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(question.size())) return out;
    const auto data = read_all(fd.get(), 4 << 20, &until);
    if (auto found = data ? Json::parse(*data) : std::nullopt; found && found->type == Json::Array)
        for (Json &w : found->items)
            if (w.is_object()) out.push(std::move(w));
    return out;
}

// ---- games ------------------------------------------------------------------------------------------------

double Games::next_walk() const { return walked + look_every(); }

// Update game and pids from the process list, the windows and the card. A window event asks for a walk through
// the processes; otherwise it happens now and then.
const Json &Games::check(const Json &holders, bool walk) {
    const double now = monotonic();
    const bool running = game["running"].truthy();
    // A window that opens or goes may belong to a program that took its name only after we looked at it, as Wine's do: all of them.
    if (walk) news = {};
    if (walk || running || (stale && now - walked >= look_every())) {
        launched = launched_games(news.with(launched));
        walked = now;
        stale = !follows_events;
        news = {.all = !follows_events, .pids = {}};
    }
    std::array<std::map<int, std::optional<string>>, 3> found;
    for (auto &[p, label] : launched)
        if (proc::stat(p)) found[0][p] = label;
    const Json on_screen = hypr.windows();
    windows.clear();
    for (const Json &w : on_screen.items) windows.insert(pid_of(w["pid"]));
    found[1] = window_games(on_screen, holders);
    for (const Json &h : holders.items)
        if (h["kind"].text == "game" && h["mib"].integer() >= 200)
            for (const Json &p : h["pids"].items) found[2][pid_of(p)] = h["label"].str();
    std::set<int> all;
    for (auto &signal : found)
        for (auto &[p, _] : signal) all.insert(p);
    if (!all.empty()) {
        if (!running) {
            game = no_game();
            game.set("running", true);
            game.set("since", wall_seconds());
            rank = 9;
            pids.clear();
        }
        for (int r = 0; const auto &here : found) {
            string label;
            for (auto &[_, v] : here)
                if (v && !v->empty()) { label = *v; break; }
            if (!label.empty() && r <= rank) {
                game.set("label", label);
                rank = r;
                break;
            }
            r++;
        }
        if (!game["label"].truthy()) game.set("label", "Game");
        pids = all;
        seen = now;
    } else if (running) {
        // Alt-tab takes a full-screen game off the list of signals, not out of the process list.
        std::erase_if(pids, [](int p) { return !proc::stat(p); });
        if (!pids.empty()) seen = now;
        else if (now - seen >= GRACE) game = no_game();
    }
    return game;
}

// ---- priorities -------------------------------------------------------------------------------------------

// Lower the background units not yet lowered. Safe to call again and again. The user manager takes its time for each, and the game that
// has just begun fills the memory meanwhile, so the rest waits until the guard had a look.
bool priorities::apply(const std::set<int> &game_pids) {
    const double begun = monotonic();
    bool one = false;           // is lowered now: those that fail must not keep it going for ever
    std::set<int> keep = game_pids;
    for (int p : game_pids)
        for (auto &a : proc::ancestors(p)) keep.insert(a.pid);
    vector<string> lower;
    std::set<string> spare;
    for (auto &[unit, found] : units()) {
        std::map<int, string> comms;
        for (int p : found)
            if (auto s = proc::stat(p)) comms[p] = s->comm;
        const bool part_of_play = std::any_of(comms.begin(), comms.end(), [](auto &c) { return DESKTOP.contains(c.second) || KEEP.contains(c.second); });
        if (in(found, getpid()) || meets(keep, found) || part_of_play)
            spare.insert(unit);
        else if ((!mine().server.empty() && unit.starts_with(mine().server)) || unit.starts_with("entropy-agent-local-model-") || unit.starts_with("omarchy-agent-local-model-") ||
                 std::ranges::any_of(mine().background, [&](const string &x) { return unit.starts_with(x); }) ||
                 std::any_of(comms.begin(), comms.end(), [](auto &c) { return is_worker(c.first, c.second); }))
            lower.push_back(unit);
    }
    Json saved = saved_weights();
    if (std::any_of(spare.begin(), spare.end(), [&](const string &u) { return saved.find(u); })) {
        restore(&spare);        // a game was started from a terminal that had been lowered
        saved = saved_weights();
    }
    const string cores = efficiency_cores();
    for (const string &unit : lower) {
        if (saved.find(unit)) continue;
        if (one && monotonic() - begun > 0.1) return false;
        vector<string> show = {"show", unit};
        for (const char *w : WEIGHTS) show.insert(show.end(), {"-p", w});
        Ran ran = systemctl(show);
        if (ran.code) continue;
        std::map<string, string> old;
        for (size_t i = 0; i < ran.text.size();) {
            size_t end = std::min(ran.text.find('\n', i), ran.text.size());
            string line = ran.text.substr(i, end - i);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (size_t eq = line.find('='); eq != string::npos) old[line.substr(0, eq)] = line.substr(eq + 1);
            i = end + 1;
        }
        Json before = Json::object();
        for (const char *w : WEIGHTS) before.set(w, old[w].starts_with("[") ? "" : old[w]);
        saved.set(unit, before);
        if (!keep_weights(saved)) return true;  // before the change, so a crash can still undo it
        Json lowered = Json::object();
        lowered.set("CPUWeight", 20);
        lowered.set("IOWeight", 20);
        Json placed = lowered;
        placed.set("AllowedCPUs", cores);
        if (cores.empty() || set_unit(unit, placed)) {
            if (set_unit(unit, lowered)) {
                saved.erase(unit);
                keep_weights(saved);
                continue;
            }
        }
        one = true;
    }
    return true;
}

void priorities::restore(const std::set<string> *only) {
    Json saved = saved_weights();
    if (saved.items.empty()) return;
    std::set<string> alive;
    for (auto &[unit, _] : units()) alive.insert(unit);
    for (const string &unit : vector<string>(saved.keys)) {
        if (only && !only->contains(unit)) continue;
        if (!alive.contains(unit) || !saved[unit].is_object() || !set_unit(unit, saved[unit])) saved.erase(unit);
    }
    keep_weights(saved);
}
