// Author: etonedemid
#include "card.hpp"
#include <cmath>
#include <csignal>
#include <dlfcn.h>
#include <expected>
#include <future>
#include <netdb.h>
#include <pwd.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <fstream>
#include <thread>

extern char **environ;

const std::set<string> DESKTOP = {"Hyprland", "Xwayland", "Xorg", "quickshell", "qs", "kwin_wayland", "kwin_x11", "plasmashell", "krunner",
                                  "hyprpaper", "hypridle", "hyprlock", "hyprsunset", "swaybg", "sway", "gnome-shell", "sddm-greeter"};

namespace {

const std::map<string, string> APPS = {
    {"blender", "Blender"}, {"unity", "Unity"}, {"unityhub", "Unity Hub"}, {"brave", "Brave"}, {"chrome", "Chrome"},
    {"chromium", "Chromium"}, {"firefox", "Firefox"}, {"discord", "Discord"}, {"discord-phoenix", "Discord"},
    {"vesktop", "Discord"}, {"telegram", "Telegram"}, {"obs", "OBS"}, {"steam", "Steam"}, {"steamwebhelper", "Steam"},
    {"heroic", "Heroic"}, {"code", "VS Code"}, {"claude-desktop", "Claude"}, {"claude", "Claude"}, {"aseprite", "Aseprite"},
    {"gimp", "GIMP"}, {"krita", "Krita"}, {"godot", "Godot"}, {"resolve", "DaVinci Resolve"}, {"mpv", "mpv"}, {"vlc", "VLC"},
    {"foot", "Terminal"}, {"alacritty", "Terminal"}, {"ghostty", "Terminal"}, {"kitty", "Terminal"}, {"ffmpeg", "FFmpeg"}};

const std::set<string> WINE_PARTS = {"services", "winedevice", "explorer", "plugplay", "rpcss", "svchost", "conhost", "tabtip", "start",
                                     "wineboot", "winemenubuilder", "rundll32", "cmd", "iexplore", "steam", "steamwebhelper", "xalia"};

string strip(string s, const char *what = " \t\r\n\v\f") {
    size_t a = s.find_first_not_of(what), b = s.find_last_not_of(what);
    return a == string::npos ? "" : s.substr(a, b - a + 1);
}

string home() {
    if (const char *h = getenv("HOME")) return h;
    const passwd *p = getpwuid(getuid());
    return p ? p->pw_dir : "~";
}

Mine read_mine() {
    const string conf = env("XDG_CONFIG_HOME");
    std::ifstream in((conf.empty() ? home() + "/.config" : conf) + "/entropy/models.conf");
    Mine out;
    for (string line; std::getline(in, line);) {
        const size_t eq = line.find('=');
        const string key = strip(line.substr(0, eq)), value = eq == string::npos ? "" : strip(line.substr(eq + 1));
        if (value.empty() || key.starts_with('#')) continue;
        if (key == "qwen") out.server = value;
        else if (key == "guard") out.guard = value;
        else if (key == "background") out.background.push_back(value);
    }
    return out;
}

string errno_text(int e) { return "[Errno " + std::to_string(e) + "] " + std::generic_category().message(e); }

// ---- programs ---------------------------------------------------------------------------------------------

std::set<pid_t> detached;

// What a new program gets for its output, and its signals: none blocked, SIGPIPE as usual.
class Start {
public:
    Start(int out, int err) {
        posix_spawn_file_actions_init(&files);
        posix_spawnattr_init(&attr);
        posix_spawn_file_actions_adddup2(&files, out, 1);
        posix_spawn_file_actions_adddup2(&files, err, 2);
        sigset_t none, restored;
        sigemptyset(&none);
        sigemptyset(&restored);
        sigaddset(&restored, SIGPIPE);
        posix_spawnattr_setsigmask(&attr, &none);
        posix_spawnattr_setsigdefault(&attr, &restored);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    }
    Start(const Start &) = delete;
    Start &operator=(const Start &) = delete;
    ~Start() {
        posix_spawn_file_actions_destroy(&files);
        posix_spawnattr_destroy(&attr);
    }
    posix_spawn_file_actions_t files;
    posix_spawnattr_t attr;
};

// The pid, or an errno.
std::expected<pid_t, int> spawn(vector<string> args, int out, int err) {
    const Start how(out, err);
    vector<char *> argv;
    for (string &a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = -1;
    if (const int rc = posix_spawnp(&pid, argv.front(), &how.files, &how.attr, argv.data(), environ)) return std::unexpected(rc);
    return pid;
}

struct Output {
    bool finished = false;
    int code = 0;
    string out, err;
};

constexpr size_t MOST_SAID = 4 << 20;       // of a program or a server; nothing asked here says that much

// Run and collect what is said, for at most SECONDS. MERGE puts stderr into the same stream as stdout.
Output collect(const vector<string> &args, double seconds, bool merge) {
    struct Pipe {
        Fd read, write;
        Pipe() {
            std::array<int, 2> ends{};
            if (pipe2(ends.data(), O_CLOEXEC)) throw Failed(errno_text(errno));
            read.reset(ends[0]), write.reset(ends[1]);
        }
    };
    Output got;
    Pipe out, err;
    const auto started = spawn(args, out.write.get(), (merge ? out : err).write.get());
    out.write.reset(), err.write.reset();
    if (!started) throw Failed(errno_text(started.error()) + ": '" + args.front() + "'");
    const pid_t pid = *started;
    std::array<pollfd, 2> fds = {{{out.read.get(), POLLIN, 0}, {err.read.get(), POLLIN, 0}}};
    const std::array<string *, 2> texts = {&got.out, &got.err};
    const Deadline until(seconds);
    size_t open = fds.size();
    while (open && !until.over()) {
        if (poll(fds.data(), fds.size(), static_cast<int>(std::ceil(until.left() * 1000))) <= 0) continue;
        for (size_t i = 0; i < fds.size(); i++) {
            if (fds[i].fd < 0 || !fds[i].revents) continue;
            std::array<char, 4096> buf;
            const ssize_t n = ::read(fds[i].fd, buf.data(), buf.size());
            if (n > 0) {
                if (texts[i]->size() < MOST_SAID) texts[i]->append(buf.data(), static_cast<size_t>(n));
            } else if (!n || errno != EINTR) fds[i].fd = -1, open--;
        }
    }
    int status = 0;
    pid_t done = 0;
    while (!open && !(done = waitpid(pid, &status, WNOHANG)) && !until.over()) usleep(2000);
    if (done == pid) {
        got.finished = true;
        got.code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
    } else {
        kill(pid, SIGKILL);
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
    return got;
}

// ---- servers ----------------------------------------------------------------------------------------------

struct Answer {
    int status = 0;
    string body;
};

struct FreeAddresses {
    void operator()(addrinfo *a) const { freeaddrinfo(a); }
};
using Addresses = std::unique_ptr<addrinfo, FreeAddresses>;

// Looking a name up has no deadline of its own, and a name server that is silent takes many seconds. So it happens on a
// thread, which is left to itself when the time is over. An address in numbers needs neither.
Addresses look_up(const string &name, int port, const Deadline &until) {
    using Found = std::pair<int, Addresses>;
    const auto find = [name, service = std::to_string(port)](int flags) {
        addrinfo hints{}, *list = nullptr;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_flags = flags;
        const int rc = getaddrinfo(name.c_str(), service.c_str(), &hints, &list);
        return Found(rc, rc ? nullptr : list);
    };
    Found found = find(AI_NUMERICHOST);
    if (found.first == EAI_NONAME) {
        std::packaged_task<Found()> task([find] { return find(0); });
        auto answer = task.get_future();
        try {
            std::thread(std::move(task)).detach();
        } catch (const std::system_error &e) {
            throw Failed(errno_text(e.code().value()));
        }
        if (answer.wait_for(std::chrono::duration<double>(until.left())) != std::future_status::ready) throw Failed("timed out");
        found = answer.get();
    }
    if (found.first) throw Failed("[Errno " + std::to_string(found.first) + "] " + gai_strerror(found.first));
    return std::move(found.second);
}

Fd connect_to(const string &host, int port, const Deadline &until) {
    if (port < 0 || port > 65535) throw Failed("port must be 0-65535.");
    const bool bare = host.size() > 1 && host.front() == '[' && host.back() == ']';
    const Addresses found = look_up(bare ? host.substr(1, host.size() - 2) : host, port, until);
    string why = "getaddrinfo returns an empty list";
    for (const addrinfo *a = found.get(); a; a = a->ai_next) {
        Fd s(socket(a->ai_family, a->ai_socktype | SOCK_CLOEXEC | SOCK_NONBLOCK, a->ai_protocol));
        if (!s) { why = errno_text(errno); continue; }
        int err = connect(s.get(), a->ai_addr, a->ai_addrlen) ? errno : 0;
        if (err == EINPROGRESS) {
            if (!until.wait(s.get(), POLLOUT)) throw Failed("timed out");
            socklen_t len = sizeof err;
            getsockopt(s.get(), SOL_SOCKET, SO_ERROR, &err, &len);
        }
        if (!err) return s;
        why = errno_text(err);
    }
    throw Failed(why);
}

Failed bad(const string &why) { return Failed("bad answer: " + why); }

// What a server says, as it comes in.
class Incoming {
public:
    Incoming(int fd, const Deadline &deadline) : from(fd), until(deadline) {}

    // The next line, without its end.
    string line() {
        size_t end, seen = at;
        while ((end = data.find('\n', seen)) == string::npos) {
            seen = data.size();
            if (!more()) throw bad("Remote end closed connection without response");
        }
        string out = data.substr(at, end - at);
        at = end + 1;
        if (!out.empty() && out.back() == '\r') out.pop_back();
        return out;
    }
    // The next N bytes, or as many as come.
    string some(size_t n) {
        while (data.size() - at < n && more()) {}
        string out = data.substr(at, n);
        at += out.size();
        return out;
    }
    string rest() { return some(string::npos); }
    size_t used() const { return at; }

private:
    bool more() {
        std::array<char, 8192> buf;
        for (;;) {
            const ssize_t n = recv(from, buf.data(), buf.size(), 0);
            if (n > 0) {
                data.append(buf.data(), static_cast<size_t>(n));
                if (data.size() > 2 * MOST_SAID) throw bad("it does not end");
                return true;
            }
            if (!n) return false;
            if (errno == EINTR) continue;
            if (errno != EAGAIN) throw Failed(errno_text(errno));
            if (!until.wait(from, POLLIN)) throw Failed(errno == ETIMEDOUT ? "timed out" : errno_text(errno));
        }
    }
    int from;
    const Deadline &until;
    string data;
    size_t at = 0;
};

// One request, one answer; the whole body, however the server frames it, and all of it within TIMEOUT.
Answer http(int port, const string &method, const string &path, const Json *body = nullptr,
            const string &host = "127.0.0.1", double timeout = 5) {
    const Deadline until(timeout);
    const Fd s = connect_to(host, port, until);
    const string send_body = body ? body->dump(true, false) : "";
    string request = method + " " + path + " HTTP/1.1\r\nHost: " + host + (port == 80 ? "" : ":" + std::to_string(port)) +
                     "\r\nAccept-Encoding: identity\r\n";
    if (body || method == "POST") request += "Content-Length: " + std::to_string(send_body.size()) + "\r\n";
    request += "Content-Type: application/json\r\n\r\n" + send_body;
    for (std::string_view left = request; !left.empty();) {
        const ssize_t n = send(s.get(), left.data(), left.size(), MSG_NOSIGNAL);
        if (n >= 0) left.remove_prefix(static_cast<size_t>(n));
        else if (errno == EAGAIN) {
            if (!until.wait(s.get(), POLLOUT)) throw Failed("timed out");
        } else if (errno != EINTR) throw Failed(errno_text(errno));
    }
    Incoming in(s.get(), until);
    Answer answer;
    std::optional<size_t> length;
    bool chunked = false;
    do {
        const string first = in.line();
        const size_t space = first.find(' ');
        if (!first.starts_with("HTTP/") || space == string::npos) throw bad(first);
        const auto status = words(first, 2);
        answer.status = status.size() < 2 ? 0 : number<int>(status[1]).value_or(0);
        if (answer.status < 100 || answer.status > 999) throw bad(first);
        length.reset(), chunked = false;
        for (string h; !(h = in.line()).empty();) {
            if (in.used() > 1 << 18) throw bad("its head does not end");
            const size_t colon = h.find(':');
            if (colon == string::npos) continue;
            const string key = lower(h.substr(0, colon)), value = strip(h.substr(colon + 1));
            if (key == "content-length" && digits(value)) length = number<size_t>(value).value_or(SIZE_MAX);
            if (key == "transfer-encoding" && lower(value) == "chunked") chunked = true;
        }
    } while (answer.status == 100);
    if (answer.status == 204 || answer.status == 304) return answer;
    if (chunked) {
        for (;;) {
            const string head = in.line();
            const auto n = number<size_t>(std::string_view(head).substr(0, head.find_first_not_of("0123456789abcdefABCDEF")), 16);
            const string part = n && *n <= MOST_SAID ? in.some(*n) : "";
            if (!n || part.size() < *n) throw bad("IncompleteRead(" + std::to_string(answer.body.size()) + " bytes read)");
            if (!*n) break;
            answer.body += part;
            in.line();
        }
    } else if (length) {
        if (*length > MOST_SAID) throw bad(std::to_string(*length) + " bytes are too many");
        answer.body = in.some(*length);
        if (answer.body.size() < *length)
            throw bad("IncompleteRead(" + std::to_string(answer.body.size()) + " bytes read, " +
                      std::to_string(*length - answer.body.size()) + " more expected)");
    } else answer.body = in.rest();
    return answer;
}

std::pair<string, int> ollama_address() {
    string value = env("OLLAMA_HOST");
    if (size_t at = value.rfind("://"); at != string::npos) value = value.substr(at + 3);
    value = strip(value, "/");
    string host = value, port;
    if (size_t colon = value.rfind(':'); colon != string::npos) host = value.substr(0, colon), port = value.substr(colon + 1);
    if (host.empty() || host == "0.0.0.0" || host == "[::]") host = "127.0.0.1";
    return {host, digits(port) ? number<int>(port).value_or(65536) : 11434};
}

// The port a server was started on, read from its command line or a parent's.
int port_of(const Json &holder, std::initializer_list<const char *> flags, int fallback) {
    for (const Json &p : holder["pids"].items) {
        const int pid = static_cast<int>(p.integer());
        vector<vector<string>> lines = {proc::argv(pid)};
        for (const auto &a : proc::ancestors(pid, 3)) lines.push_back(a.args);
        for (const auto &args : lines)
            for (size_t i = 0; i < args.size(); i++) {
                size_t eq = args[i].find('=');
                string flag = args[i].substr(0, eq);
                if (std::none_of(flags.begin(), flags.end(), [&](const char *f) { return flag == f; })) continue;
                string value = eq != string::npos ? args[i].substr(eq + 1) : i + 1 < args.size() ? args[i + 1] : "";
                if (size_t colon = value.rfind(':'); colon != string::npos) value = value.substr(colon + 1);
                if (digits(value)) return std::min(number<int>(value).value_or(65536), 65536);
            }
    }
    return fallback;
}

std::optional<string> lms_path() {
    string path = env("PATH") + ":" + home() + "/.lmstudio/bin";
    for (size_t i = 0; i <= path.size();) {
        size_t end = std::min(path.find(':', i), path.size());
        string dir = path.substr(i, end - i), p = dir + "/lms";
        struct ::stat st;
        if (!dir.empty() && !access(p.c_str(), X_OK) && !::stat(p.c_str(), &st) && S_ISREG(st.st_mode)) return p;
        i = end + 1;
    }
    return std::nullopt;
}

string run_lms(vector<string> args, bool wait = true) {
    auto path = lms_path();
    if (!path) throw Failed("the lms command is not installed");
    args.insert(args.begin(), *path);
    if (!wait) {
        launch(args);
        return "";
    }
    Output got = collect(args, 120, true);
    if (!got.finished) throw Failed("lms did not finish");
    if (got.code) {
        string text = strip(got.out);
        size_t at = text.find_last_of("\r\n");
        throw Failed(text.empty() ? "lms failed" : text.substr(at == string::npos ? 0 : at + 1));
    }
    return got.out;
}

string join(const vector<string> &parts, const char *with) {
    string out;
    for (const string &p : parts) out += (out.empty() ? "" : with) + p;
    return out;
}
vector<string> strings(const Json &list) {
    vector<string> out;
    for (const Json &v : list.items) out.push_back(v.str());
    return out;
}

// Ask one holder to release the card in its own way. Returns the note to show; MODELS gets what to reload.
string let_go(const Json &holder, bool wait, Json &models) {
    const string i = holder["id"].str();
    if (i == "qwen") {
        Ran r = systemctl({"stop", "--no-block", mine().server});
        if (r.code) throw Failed(r.text.empty() ? "could not stop " + mine().server : r.text);
        return "It loads again on its next request.";
    }
    if (i == "ollama") {
        auto [host, port] = ollama_address();
        const Answer a = http(port, "GET", "/api/ps", nullptr, host);
        const auto loaded = Json::parse(a.body, {"models"});
        if (a.status != 200 || !loaded || !loaded->is_object()) throw Failed("Ollama's API answered " + std::to_string(a.status));
        for (const Json &m : (*loaded)["models"].items) models.push(m["model"].truthy() ? m["model"] : m["name"]);
        for (const Json &m : models.items) {
            Json body = Json::object();
            body.set("model", m);
            body.set("keep_alive", 0);
            int status = http(port, "POST", "/api/generate", &body, host).status;
            if (status != 200) throw Failed("Ollama would not unload " + m.str() + " (" + std::to_string(status) + ")");
        }
        return "";
    }
    if (i == "comfyui") {
        int port = port_of(holder, {"--port"}, 8188);
        string note;
        try {
            const auto queue = Json::parse(http(port, "GET", "/queue").body, {"queue_running"});
            if (queue && (*queue)["queue_running"].truthy()) note = "It is working on a job and lets go when the job ends.";
        } catch (const Failed &) {
        }
        Json body = Json::object();
        body.set("unload_models", true);
        body.set("free_memory", true);
        int status = http(port, "POST", "/free", &body).status;
        if (status != 200) throw Failed("ComfyUI answered " + std::to_string(status));
        return note;
    }
    if (i == "llama-swap") {
        int status = http(port_of(holder, {"-listen", "--listen"}, 8080), "GET", "/unload", nullptr, "127.0.0.1", 20).status;
        if (status != 200) throw Failed("llama-swap answered " + std::to_string(status));
        return "It loads again on its next request.";
    }
    if (i == "lmstudio") {
        if (wait) {
            auto list = Json::parse(run_lms({"ps", "--json"}));
            if (list && list->type == Json::Array)
                for (const Json &m : list->items) {
                    const Json &name = m["identifier"].truthy() ? m["identifier"] : m["modelKey"];
                    if (name.truthy()) models.push(name);
                }
        }
        run_lms({"unload", "--all"}, wait);
        return "";
    }
    throw Failed("there is no way to ask it");
}

// What was asked to let go, kept in the runtime folder so the warden and the command agree.
struct Parked {
    Fd lock;
    Json data;
    string before;
    Parked() {
        if (!make_dirs(runtime())) throw OsError(errno, runtime());
        lock = Fd(open(runtime("parked.lock").c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666));
        if (!lock) throw OsError(errno, runtime("parked.lock"));
        // Whoever has it writes one file and lets go.
        for (const Deadline until(5); flock(lock.get(), LOCK_EX | LOCK_NB); usleep(5000))
            if ((errno != EWOULDBLOCK && errno != EINTR) || until.over()) throw OsError(errno, runtime("parked.lock"));
        data = read_json(runtime("parked.json"), Json::object());
        before = data.dump(true, false);
    }
    // Writes what changed. Call it where the failure can be reported; the lock goes with the object.
    void save() {
        if (data.dump(true, false) != before && !write_json(runtime("parked.json"), data))
            throw OsError(errno, runtime("parked.json"));
        before = data.dump(true, false);
    }
};

Json parked_json() { return read_json(runtime("parked.json"), Json::object()); }

Json sorted_names(const std::set<string> &names) {
    Json out = Json::array();
    for (const string &n : names) out.push(n);
    return out;
}

// Drop entries whose model is back on the card (its server loaded it again). Returns the ids still parked.
std::set<string> forget_reloaded(const Json &held) {
    std::set<string> back;
    for (const Json &h : held.items)
        if (h["mib"].integer() >= MODEL_LOADED_MIB) back.insert(h["id"].str());
    Json data = parked_json();
    if (std::any_of(data.keys.begin(), data.keys.end(), [&](const string &k) { return back.contains(k); })) {
        Parked parked;
        for (const string &k : vector<string>(parked.data.keys))
            if (back.contains(k) && wall() - parked.data[k]["at"].num() > 30) parked.data.erase(k);
        parked.save();
        data = parked.data;
    }
    return {data.keys.begin(), data.keys.end()};
}

// With a fake card, freeing and restoring edit the file.
void simulate(const vector<string> &ids, const vector<Json> &back = {}) {
    Json data = shaped(read_json(fake_path(), Json::object()));
    Json kept = Json::array();
    double used = data["used"].num();
    for (const Json &h : data["holders"].items)
        if (in(ids, h["id"].str())) used -= h["mib"].num();
        else kept.push(h);
    std::set<string> parked, returned;
    for (const string &n : strings(data["parked"])) parked.insert(n);
    parked.insert(ids.begin(), ids.end());
    for (const Json &h : back)
        if (h.truthy()) {
            kept.push(h);
            used += h["mib"].num();
            returned.insert(h["id"].str());
        }
    for (const string &n : returned) parked.erase(n);
    data.set("holders", kept);
    data.set("used", static_cast<long>(std::max(0.0, used)));
    data.set("parked", sorted_names(parked));
    if (!write_json(fake_path(), data)) throw OsError(errno, fake_path());
}

string gib(double mib) {
    std::array<char, 32> buf{};
    const auto end = std::to_chars(buf.begin(), buf.end(), mib / 1024, std::chars_format::fixed, 1);
    return (end.ec == std::errc() ? string(buf.begin(), end.ptr) : "?") + " GB";
}

// ---- what is what -----------------------------------------------------------------------------------------

string slug(const string &text) {
    string out;
    for (char c : lower(text))
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
        else if (!out.empty() && out.back() != '-') out += '-';
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? "unknown" : out;
}

struct Who {
    string id, label, kind;
    bool freeable = false;
};

// Set when the process is a game or a part of one.
std::optional<std::pair<string, string>> game_of(int pid, const string &comm, const vector<string> &args, const string &exe) {
    using Game = std::pair<string, string>;
    const string head = args.empty() ? comm : base(args[0]);
    const string stem = lower(head).ends_with(".exe") ? head.substr(0, head.size() - 4) : head;
    const string name = base(exe);
    auto env = proc::environ_of(pid);
    if (comm == "cold_start" || name == "cold_start" || stem == "cold_start") {
        if (dev_run(args, env)) return std::nullopt;
        return Game{"game:cold-start", "Cold Start"};
    }
    for (const char *n : {"steam", "steamwebhelper", "heroic"})
        if (name == n || comm == n) return std::nullopt;
    string appid = env["SteamAppId"].empty() ? env["STEAM_COMPAT_APP_ID"] : env["SteamAppId"];
    if (!appid.empty() && appid != "0" && digits(appid) && !wine_part(stem))
        return Game{"game:steam-" + appid, steam_name(appid).value_or(stem)};
    if (lower(head).ends_with(".exe") || name.starts_with("wine")) {
        if (wine_part(stem) || stem.starts_with("wine") || dev_run(args, env)) return std::nullopt;
        return Game{"game:" + slug(stem), stem};
    }
    if (comm == "gamescope") {
        if (in(args, "headless")) return std::nullopt;
        return Game{"game:gamescope", "Gamescope game"};
    }
    if (!in(args, "--type=gpu-process"))
        for (auto &a : proc::ancestors(pid))
            if (a.comm == "heroic" || (!a.args.empty() && base(a.args[0]) == "heroic")) return Game{"game:" + slug(stem), stem};
    return std::nullopt;
}

// "vllm" as a word of its own, a file of a folder, or the start of a file name.
bool mentions_vllm(const string &line) {
    for (size_t at = line.find("vllm"); at != string::npos; at = line.find("vllm", at + 1)) {
        char before = at ? line[at - 1] : ' ', after = at + 4 < line.size() ? line[at + 4] : ' ';
        if ((before == ' ' || before == '/') && (after == ' ' || after == '.')) return true;
    }
    return false;
}

Who classify(int pid) {
    auto s = proc::stat(pid);
    const string comm = s ? s->comm : "";
    const vector<string> args = proc::argv(pid);
    string exe = proc::link(pid, "exe");
    if (exe.empty()) exe = args.empty() ? comm : args[0];
    const string name = base(exe);
    // Electron programs rewrite their command line into one string.
    const string head = args.empty() ? comm : base(args[0].substr(0, args[0].find(" --")));
    const string unit = proc::unit_of(pid);
    const string line = lower(join(args, " "));
    std::optional<vector<proc::Parent>> parents;
    auto under = [&](const string &wanted) {
        if (!parents) parents = proc::ancestors(pid);
        for (auto &a : *parents)
            if (a.comm == wanted || (!a.args.empty() && base(a.args[0]) == wanted)) return true;
        return false;
    };

    if (DESKTOP.contains(comm) || DESKTOP.contains(name) || DESKTOP.contains(head) || name.starts_with("xdg-desktop-portal") || name.starts_with("polkit-"))
        return {"desktop", "Desktop", "desktop"};
    if (!unit.empty() && unit == mine().server) return {"qwen", "Qwen", "model"};
    if (unit == "llama-swap.service" || under("llama-swap")) return {"llama-swap", "llama-swap", "model"};
    if (comm == "ollama" || name == "ollama" || exe.find("/ollama/") != string::npos || under("ollama")) return {"ollama", "Ollama", "model"};
    for (const char *x : {"/.lmstudio/", "lm-studio", "lm studio", "lmstudio"})
        if (exe.find(x) != string::npos || line.find(x) != string::npos) return {"lmstudio", "LM Studio", "model"};
    if (name.starts_with("python") && (line.find("comfyui") != string::npos || lower(proc::link(pid, "cwd")).find("comfyui") != string::npos))
        return {"comfyui", "ComfyUI", "model"};
    if (mentions_vllm(line)) return {"vllm", "vLLM", "model"};
    if (name == "llama-server" || name == "llama-cli") return {"llama-server", "llama.cpp", "model"};
    if (auto game = game_of(pid, comm, args, exe)) return {game->first, game->second, "game"};
    for (const string &candidate : {name, head, comm})
        if (auto it = APPS.find(lower(candidate)); it != APPS.end()) return {"app:" + slug(it->second), it->second, "app"};
    const string label = !head.empty() ? head : !name.empty() ? name : "Unknown";
    return {"app:" + slug(label), label, "app"};
}

bool can_free(const Who &who, int pid) {
    if (who.id == "qwen") return !mine().server.empty() && proc::unit_of(pid) == mine().server;
    if (who.id == "lmstudio") return lms_path().has_value();
    return who.id == "ollama" || who.id == "comfyui" || who.id == "llama-swap";
}

// NVML clears some 20 MB it never uses and it would stay resident for good. Hand large anonymous regions to
// swap: their content is untouched, and compressed swap (zram) keeps pages of zeros for nothing.
void page_out_buffers() {
    const string maps = read_file("/proc/self/maps").value_or("");
    for (size_t i = 0; i < maps.size();) {
        const size_t end = std::min(maps.find('\n', i), maps.size());
        // "from-to perms offset device inode", and a path when it is a file
        const auto fields = words(std::string_view(maps).substr(i, end - i), 6);
        i = end + 1;
        if (fields.size() != 5 || fields[1] != "rw-p") continue;
        const size_t dash = fields[0].find('-');
        const auto from = number<uintptr_t>(fields[0].substr(0, dash), 16);
        const auto to = number<uintptr_t>(fields[0].substr(std::min(dash, fields[0].size() - 1) + 1), 16);
        if (from && to && *to > *from && *to - *from >= 4 << 20) madvise(reinterpret_cast<void *>(*from), *to - *from, MADV_PAGEOUT);
    }
}

struct Memory {
    unsigned version = static_cast<unsigned>(sizeof(Memory)) | 2u << 24;
    unsigned long long total = 0, reserved = 0, free = 0, used = 0;
};
struct Utilization {
    unsigned gpu = 0, memory = 0;
};
struct Process {
    unsigned pid;
    unsigned long long used;
    unsigned gi, ci;
};

}

OsError::OsError(int error, const string &path) : Failed(errno_text(error) + ": '" + path + "'"), err(error) {}

Ran command(const vector<string> &args, double seconds) {
    try {
        Output got = collect(args, seconds, false);
        if (!got.finished) {
            string shown;
            for (const string &a : args) shown += (shown.empty() ? "'" : ", '") + a + "'";
            return {1, "Command '[" + shown + "]' timed out after " + std::to_string(std::lround(seconds)) + " seconds"};
        }
        return {got.code, strip(got.out + got.err)};
    } catch (const Failed &e) {
        return {1, e.what()};
    }
}

void launch(const vector<string> &args, bool heard) {
    const Fd null(open("/dev/null", O_WRONLY | O_CLOEXEC));
    const auto pid = spawn(args, heard ? STDOUT_FILENO : null.get(), heard ? STDERR_FILENO : null.get());
    if (!pid) throw Failed(errno_text(pid.error()) + ": '" + args.front() + "'");
    detached.insert(*pid);
}

void send_off(const vector<string> &args, bool heard) {
    try {
        launch(args, heard);
    } catch (const Failed &e) {
        const string what = e.what();
        fprintf(stderr, "%s\n", what.c_str());
    }
}

const Mine &mine() {
    static const Mine read = read_mine();
    return read;
}

Ran systemctl(vector<string> args) {
    args.insert(args.begin(), {"systemctl", "--user"});
    return command(args);
}

void reap() {
    for (auto it = detached.begin(); it != detached.end();)
        it = waitpid(*it, nullptr, WNOHANG) ? detached.erase(it) : std::next(it);
}

// A run of Cold Start that draws for a test, not for a player.
bool dev_run(const vector<string> &args, const std::map<string, string> &env) {
    for (size_t i = 1; i < args.size(); i++) {
        for (const char *flag : {"--shot", "--shot-window", "--playtest", "--map-check", "--mod-check"})
            if (args[i] == flag) return true;
        if (args[i].find("selftest") != string::npos) return true;
    }
    auto get = [&](const char *k) { auto it = env.find(k); return it == env.end() ? string() : it->second; };
    string video = get("SDL_VIDEODRIVER");
    if (video.empty()) video = get("SDL_VIDEO_DRIVER");
    return video == "offscreen" || video == "dummy" || env.contains("COLD_START_SHOT_HIDDEN");
}

bool wine_part(const string &stem) { return WINE_PARTS.contains(lower(stem)); }

bool app_label(const string &label) {
    for (auto &[_, l] : APPS)
        if (l == label) return true;
    return false;
}

// A game's name from Steam's own manifests.
std::optional<string> steam_name(const string &appid) {
    static std::map<string, std::optional<string>> names;
    if (auto it = names.find(appid); it != names.end()) return it->second;
    // Every "KEY" followed by a quoted value, as Valve's text format writes it.
    auto values = [](const string &text, const string &key) {
        vector<string> out;
        for (size_t at = text.find(key); at != string::npos; at = text.find(key, at + 1)) {
            size_t i = at + key.size(), from = i;
            while (i < text.size() && isspace(static_cast<unsigned char>(text[i]))) i++;
            if (i == from || i >= text.size() || text[i] != '"') continue;
            size_t end = text.find('"', i + 1);
            if (end != string::npos && end > i + 1) out.push_back(text.substr(i + 1, end - i - 1));
        }
        return out;
    };
    const string root = home() + "/.local/share/Steam";
    vector<string> libraries = {root};
    if (auto text = read_file(root + "/steamapps/libraryfolders.vdf"))
        for (string &p : values(*text, "\"path\"")) libraries.push_back(p);
    size_t zeros = std::min(appid.find_first_not_of('0'), appid.size() - 1);
    std::optional<string> name;
    for (const string &lib : libraries)
        if (auto text = read_file(lib + "/steamapps/appmanifest_" + appid.substr(zeros) + ".acf")) {
            auto found = values(*text, "\"name\"");
            if (!found.empty()) name = found[0];
            break;
        }
    return names[appid] = name;
}

Json holders(const vector<std::pair<int, long>> &processes) {
    static std::map<std::pair<int, long>, Who> known;      // (pid, start): reading a process once is enough
    std::set<std::pair<int, long>> alive;
    vector<Json> out;
    for (auto [pid, mib] : processes) {
        auto s = proc::stat(pid);
        if (!s) continue;
        std::pair key{pid, s->start};
        alive.insert(key);
        auto it = known.find(key);
        if (it == known.end()) {
            Who who = classify(pid);
            who.freeable = can_free(who, pid);
            it = known.emplace(key, who).first;
        }
        const Who &who = it->second;
        auto h = std::find_if(out.begin(), out.end(), [&](const Json &x) { return x["id"].text == who.id; });
        if (h == out.end()) {
            Json fresh = Json::object();
            fresh.set("id", who.id);
            fresh.set("label", who.label);
            fresh.set("kind", who.kind);
            fresh.set("mib", 0);
            fresh.set("pids", Json::array());
            fresh.set("freeable", false);
            h = out.insert(out.end(), fresh);
        }
        h->set("mib", (*h)["mib"].integer() + mib);
        h->find("pids")->push(pid);
        h->set("freeable", (*h)["freeable"].flag || who.freeable);
    }
    std::erase_if(known, [&](const auto &entry) { return !alive.contains(entry.first); });
    for (Json &h : out) std::sort(h.find("pids")->items.begin(), h.find("pids")->items.end(), [](const Json &a, const Json &b) { return a.integer() < b.integer(); });
    std::sort(out.begin(), out.end(), [](const Json &a, const Json &b) {
        return a["mib"].integer() != b["mib"].integer() ? a["mib"].integer() > b["mib"].integer() : a["id"].text < b["id"].text;
    });
    Json list = Json::array();
    list.items = std::move(out);
    return list;
}

// ---- the card ---------------------------------------------------------------------------------------------

// Ask NVML: 0 when it did as it was told. The types of what is given have to be the ones of its header.
template <class... A> int Card::call(const char *name, A... with) {
    void *found = dlsym(lib, name);
    if (!found) throw Failed(string("NVML lacks ") + name);
    return reinterpret_cast<int (*)(A...)>(found)(with...);
}

void Card::open() {
    const string name = env("ENTROPY_NVML");
    if (name.empty() && !exists("/proc/driver/nvidia")) throw Failed("no NVIDIA driver");  // loading NVML to hear the same costs memory
    if (!lib) lib = dlopen(name.empty() ? "libnvidia-ml.so.1" : name.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) throw Failed("no NVML library");
    if (call("nvmlInit_v2")) {
        page_out_buffers();
        throw Failed("NVML does not start");
    }
    running = true;
    if (call("nvmlDeviceGetHandleByIndex_v2", 0u, &dev)) throw Failed("NVML finds no card");
    page_out_buffers();
}

void Card::close() {
    if (running && dlsym(lib, "nvmlShutdown")) call("nvmlShutdown");
    running = false;
    dev = nullptr;
    list_at = -1e18;
}

bool Card::read(Json &state, vector<std::pair<int, long>> &processes) {
    if (!running && monotonic() < retry_at) return false;
    try {
        if (!running || !dev) close(), open();
        Memory mem;
        if (call("nvmlDeviceGetMemoryInfo_v2", dev, &mem)) throw Failed("the card stopped answering");
        std::array<char, 97> name{};        // the last one stays 0
        call("nvmlDeviceGetName", dev, name.data(), 96u);
        Utilization util;
        call("nvmlDeviceGetUtilizationRates", dev, &util);
        // The lists take the driver ten times as long as everything else here.
        constexpr double LIST_HOLDS = 60;
        const bool same = mem.used == list_used && monotonic() - list_at < LIST_HOLDS &&
                          std::ranges::all_of(list, [](const auto &p) { return proc::stat(p.first).has_value(); });
        if (!same) list.clear(), list_used = mem.used, list_at = monotonic();
        for (const char *which : {"nvmlDeviceGetComputeRunningProcesses_v3", "nvmlDeviceGetGraphicsRunningProcesses_v3"}) {
            if (same) break;
            unsigned n = 64;
            for (int attempt = 0; attempt < 3 && n < 1u << 16; attempt++) {
                vector<Process> buf(n);
                const int rc = call(which, dev, &n, buf.data());
                if (rc == 7) { n += 16; continue; }         // the buffer was too small
                if (rc) { list_at = -1e18; break; }         // not given: asked again at the next look
                buf.resize(std::min<size_t>(n, buf.size()));
                for (const Process &p : buf) {
                    const long mib = p.used >= 1ull << 62 ? 0 : static_cast<long>(p.used >> 20);
                    const int pid = static_cast<int>(p.pid);
                    auto at = std::find_if(list.begin(), list.end(), [&](auto &x) { return x.first == pid; });
                    if (at == list.end()) list.push_back({pid, mib});
                    else at->second = std::max(at->second, mib);
                }
                break;
            }
        }
        processes = list;
        string label = name.data();
        if (label.starts_with("NVIDIA ")) label.erase(0, 7);
        for (size_t at; (at = label.find("GeForce ")) != string::npos;) label.erase(at, 8);
        // A reading the card does not give is 0.
        const auto reading = [&](const char *what, auto... sensor) {
            unsigned v = 0;
            return call(what, dev, sensor..., &v) ? 0u : v;
        };
        const unsigned temp = reading("nvmlDeviceGetTemperature", 0), watts = reading("nvmlDeviceGetPowerUsage"),
                       limit = reading("nvmlDeviceGetEnforcedPowerLimit");
        const auto whole = [](auto v) { return static_cast<long long>(v); };
        state.set("name", label);
        state.set("used", whole(mem.used >> 20));
        state.set("total", whole(mem.total >> 20));
        state.set("util", whole(util.gpu));
        state.set("temp", whole(temp));
        state.set("watts", whole(std::nearbyint(watts / 1000.0)));
        state.set("limit", whole(std::nearbyint(limit / 1000.0)));
        return true;
    } catch (const Failed &) {
        close();
        retry_at = monotonic() + 60;        // no driver: asking again at every sample costs too much
        return false;
    }
}

// ---- the state --------------------------------------------------------------------------------------------

Json no_game() {
    Json g = Json::object();
    g.set("running", false);
    g.set("label", Json());
    g.set("since", Json());
    return g;
}

static Json empty_state() {
    Json j = Json::object();
    j.set("version", 1);
    j.set("present", false);
    j.set("name", "");
    for (const char *k : {"used", "total", "util", "temp", "watts", "limit"}) j.set(k, 0);
    j.set("holders", Json::array());
    return j;
}

const char *fake_path() {
    const char *p = getenv("ENTROPY_FAKE_GPU");
    return p && *p ? p : nullptr;
}

bool real_actions() { return !fake_path() || !env("ENTROPY_REAL_ACTIONS").empty(); }

static long bounded(const Json &v) {
    double n = v.is_number() ? v.num() : 0;
    return n > -1e12 && n < 1e12 ? static_cast<long>(n) : 0;
}

// DATA, from a file, in the shape that everything here counts on: a wrong kind of value is as good as none.
Json shaped(const Json &data) {
    Json out = empty_state();
    for (size_t i = 0; i < data.keys.size(); i++) out.set(data.keys[i], data.items[i]);
    out.set("version", 1);
    const Json *present = data.find("present");
    out.set("present", present ? present->truthy() : data.truthy());
    out.set("name", out["name"].truthy() ? out["name"].str() : "");
    for (const char *k : {"used", "total", "util", "temp", "watts", "limit"}) out.set(k, bounded(out[k]));
    Json list = Json::array();
    for (const Json &h : data["holders"].items) {
        if (!h.is_object() || !h["id"].truthy()) continue;
        Json n = h;
        n.set("id", h["id"].str());
        n.set("label", h["label"].truthy() ? h["label"].str() : h["id"].str());
        n.set("kind", h["kind"].truthy() ? h["kind"].str() : "app");
        n.set("mib", bounded(h["mib"]));
        Json pids = Json::array();
        if (h["pids"].type == Json::Array)
            for (const Json &p : h["pids"].items)
                if (p.is_int()) pids.push(p);
        n.set("pids", pids);
        n.set("freeable", h["freeable"].truthy());
        list.push(n);
    }
    if (data["holders"].type != Json::Array) list = Json::array();
    out.set("holders", list);
    Json parked = Json::array();
    if (data["parked"].type == Json::Array)
        for (const Json &x : data["parked"].items) parked.push(x.str());
    out.set("parked", parked);
    Json game = no_game();
    const Json &given = data["game"];
    for (size_t i = 0; given.is_object() && i < given.keys.size(); i++) game.set(given.keys[i], given.items[i]);
    game.set("running", given["running"].truthy());
    game.set("label", given["label"].truthy() ? Json(given["label"].str()) : Json());
    out.set("game", game);
    return out;
}

Json sample(Card &card) {
    if (const char *path = fake_path()) return shaped(read_json(path, Json::object()));
    Json state = Json::object();
    vector<std::pair<int, long>> processes;
    state.set("version", 1);
    state.set("present", true);
    if (!card.read(state, processes)) return empty_state();
    state.set("holders", holders(processes));
    return state;
}

// Whether a warden runs: it keeps its file locked for as long. The number in the file says nothing, since that of a killed
// warden may belong to another program by now.
bool warden_runs() {
    const Fd file(open(runtime("entropyd.pid").c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    return file && flock(file.get(), LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;
}

// The warden's view of the game when it runs, else what the card shows.
static Json running_game(const Json &state) {
    if (fake_path()) {
        if (state["game"]["running"].truthy()) return state["game"];
    } else {
        const Json game = read_json(runtime("gpu.json"), Json::object())["game"];
        if (game["running"].truthy() && warden_runs()) return game;
    }
    for (const Json &h : state["holders"].items)
        if (h["kind"].text == "game" && h["mib"].integer() >= 200) {
            Json g = no_game();
            g.set("running", true);
            g.set("label", h["label"]);
            return g;
        }
    return no_game();
}

// What gpu.json lists as parked.
Json parked_ids(const Json &state) {
    std::set<string> names;
    if (!fake_path() || real_actions()) names = forget_reloaded(state["holders"]);
    Json already = state["parked"];
    if (fake_path() && !real_actions()) {
        std::sort(already.items.begin(), already.items.end(), [](const Json &a, const Json &b) { return a.str() < b.str(); });
        already.type = Json::Array;
        return already;
    }
    for (const string &n : strings(already)) names.insert(n);
    return sorted_names(names);
}

Json current(Card &card) {
    Json state = sample(card);
    state.set("game", running_game(state));
    state.set("parked", parked_ids(state));
    state.set("updated", wall_seconds());
    return state;
}

// ---- letting go and taking back ---------------------------------------------------------------------------

static Json result_of(const string &id, const Json &label, bool ok, const char *message) {
    Json r = Json::object();
    r.set("id", id);
    r.set("label", label);
    r.set("ok", ok);
    r.set("message", message);
    return r;
}

// Ask holders to let go, wait until the memory is really back, and remember what was parked.
// Returns {"freed_mib", "results": [{"id", "label", "ok", "mib", "message"}]}; Unknown on an unknown id.
Json free_holders(Card &card, const vector<string> &ids, const char *by, bool wait) {
    constexpr double settle = 25;
    const Json before = sample(card);
    auto find = [](const Json &state, const string &id) -> const Json * {
        const Json *found = nullptr;            // the last of a name wins, as in a table by name
        for (const Json &h : state["holders"].items)
            if (h["id"].text == id) found = &h;
        return found;
    };
    vector<string> unknown, here;
    for (const string &i : ids)
        if (!find(before, i)) unknown.push_back(i);
    for (const Json &h : before["holders"].items)
        if (!in(here, h["id"].text)) here.push_back(h["id"].text);
    if (!unknown.empty())
        throw Unknown("Nothing called " + join(unknown, ", ") + " is on the card. On it now: " + (here.empty() ? "nothing" : join(here, ", ")) + ".");
    vector<const Json *> targets;
    for (const string &i : ids.empty() ? here : ids) {
        const Json *h = find(before, i);
        if (!ids.empty() || (*h)["freeable"].truthy()) targets.push_back(h);
    }

    struct Asked {
        string id;
        size_t result;
        const Json *holder;
        Json models;
        long left;
    };
    vector<Json> results;
    vector<Asked> asked;
    for (const Json *h : targets) {
        const string id = (*h)["id"].text;
        Json r = Json::object();
        r.set("id", id);
        r.set("label", (*h)["label"]);
        r.set("ok", false);
        r.set("mib", 0);
        r.set("message", "");
        results.push_back(r);
        Json &out = results.back();
        if (!(*h)["freeable"].truthy()) {
            out.set("message", "It cannot be asked to let go. Close it yourself.");
            continue;
        }
        try {
            Json models = Json::array();
            if (real_actions()) out.set("message", let_go(*h, wait, models));
            auto at = std::find_if(asked.begin(), asked.end(), [&](const Asked &a) { return a.id == id; });
            Asked one{id, results.size() - 1, h, models, (*h)["mib"].integer()};
            if (at == asked.end()) asked.push_back(one);
            else *at = one;
            out.set("ok", true);
        } catch (const Failed &e) {
            out.set("message", strip(e.what()));
        }
    }
    if (!asked.empty() && !real_actions()) {
        vector<string> gone;
        for (auto &a : asked) gone.push_back(a.id);
        simulate(gone);
    }
    Json now = before;
    if (wait && !asked.empty()) {
        double deadline = monotonic() + settle, quiet = monotonic();
        bool first = true;
        for (;;) {
            now = sample(card);
            bool changed = first, gone = true;
            for (auto &a : asked) {
                const Json *h = find(now, a.id);
                long mib = h ? (*h)["mib"].integer() : 0;
                changed |= mib != a.left;
                a.left = mib;
                gone &= mib < MODEL_LOADED_MIB;
            }
            if (changed) quiet = monotonic(), first = false;
            if (gone || monotonic() > deadline || monotonic() - quiet > 6) break;
            usleep(500000);
        }
    }
    {
        Parked parked;
        for (auto &a : asked) {
            Json &r = results[a.result];
            long had = (*a.holder)["mib"].integer(), released = wait ? std::max(0L, had - a.left) : had;
            r.set("mib", released);
            if (wait && a.left >= MODEL_LOADED_MIB && released * 2 < had) {
                r.set("ok", false);
                if (!r["message"].truthy()) r.set("message", "It still holds its memory. It may be busy; try again.");
            }
            if (!wait || released >= 64 || !a.models.items.empty()) {
                Json entry = Json::object();
                entry.set("by", by);
                entry.set("label", (*a.holder)["label"]);
                entry.set("mib", released);
                entry.set("at", wall_seconds());
                entry.set("models", a.models);
                entry.set("holder", *a.holder);
                parked.data.set(a.id, entry);
            }
        }
        parked.save();
    }
    Json out = Json::object();
    out.set("freed_mib", wait ? std::max(0L, before["used"].integer() - now["used"].integer()) : 0L);
    Json list = Json::array();
    list.items = std::move(results);
    out.set("results", list);
    return out;
}

// Bring parked models back where that makes sense; the rest load by themselves when next used.
Json restore_holders(Card &card, const vector<string> &ids, bool game_running) {
    Json entries = Json::object();
    {
        Parked parked;
        for (size_t i = 0; i < parked.data.keys.size(); i++)
            if (ids.empty() || in(ids, parked.data.keys[i])) entries.set(parked.data.keys[i], parked.data.items[i]);
    }
    if (fake_path() && !real_actions()) {
        // The fake file is the truth: it may name holders never freed here, and may have been rewritten since.
        Json named = shaped(read_json(fake_path(), Json::object()))["parked"], chosen = Json::object();
        for (const string &k : strings(named)) {
            if (!ids.empty() && !in(ids, k)) continue;
            Json fallback = Json::object();
            fallback.set("label", k);
            chosen.set(k, entries.find(k) ? entries[k] : fallback);
        }
        entries = chosen;
    }
    Json results = Json::array();
    for (size_t n = 0; n < entries.keys.size(); n++) {
        const string &i = entries.keys[n];
        const Json &entry = entries.items[n];
        const Json label = entry.find("label") ? entry["label"] : Json(i);
        Json r = result_of(i, label, true, "It loads again when next used.");
        vector<string> models = strings(entry["models"]);
        if (game_running) {
            r.set("ok", false);
            r.set("message", "A game is running. Restore it after the game.");
            results.push(r);
            continue;
        }
        try {
            if (!real_actions()) {
                Json holder = entry["holder"];
                if (!holder.truthy()) {
                    holder = Json::object();
                    holder.set("id", i);
                    holder.set("label", label);
                    holder.set("kind", "model");
                    holder.set("mib", 0);
                    holder.set("pids", Json::array());
                    holder.set("freeable", true);
                }
                simulate({}, {holder});
                r.set("message", "Restored.");
            } else if (i == "qwen") {
                Json now = sample(card);
                long room = now["total"].integer() - now["used"].integer();
                if (now["present"].truthy() && room < entry["mib"].integer())
                    throw Failed("it needs " + gib(entry["mib"].num()) + " and " + gib(static_cast<double>(room)) + " is free");
                Ran ran = systemctl({"start", "--no-block", mine().server});
                if (ran.code) throw Failed(ran.text.empty() ? "could not start " + mine().server : ran.text);
                r.set("message", "Loading.");
            } else if (i == "ollama" && !models.empty()) {
                auto [host, port] = ollama_address();
                for (const string &m : models) {
                    Json body = Json::object();
                    body.set("model", m);
                    int status = http(port, "POST", "/api/generate", &body, host, 180).status;
                    if (status != 200) throw Failed("Ollama would not load " + m + " (" + std::to_string(status) + ")");
                }
                r.set("message", "Loaded " + join(models, ", ") + ".");
            } else if (i == "lmstudio" && !models.empty()) {
                for (const string &m : models) run_lms({"load", m, "-y"});
                r.set("message", "Loaded " + join(models, ", ") + ".");
            }
        } catch (const Failed &e) {
            r.set("ok", false);
            r.set("message", string(e.what()) + ". Try again, or just use it: it loads on request.");
        }
        results.push(r);
    }
    if (std::any_of(results.items.begin(), results.items.end(), [](const Json &r) { return r["ok"].flag; })) {
        Parked parked;
        for (const Json &r : results.items)
            if (r["ok"].flag) parked.data.erase(r["id"].text);
        parked.save();
    }
    Json out = Json::object();
    out.set("results", results);
    return out;
}

// After a game nothing needs starting: parked models load when next used.
void unpark_game() {
    auto by_game = [](const Json &v) { return v["by"].type == Json::String && v["by"].text == "game"; };
    Json data = parked_json();
    if (std::none_of(data.items.begin(), data.items.end(), by_game)) return;
    Parked parked;
    for (const string &k : vector<string>(parked.data.keys))
        if (by_game(parked.data[k])) parked.data.erase(k);
    parked.save();
}
