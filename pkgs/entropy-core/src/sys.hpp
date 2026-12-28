// Author: etonedemid
// Files, processes and clocks, as far as the warden needs them.
#pragma once
#include <entropy/json.hpp>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <climits>
#include <concepts>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <memory>
#include <poll.h>
#include <set>
#include <sys/stat.h>
#include <unistd.h>

using std::string;
using std::vector;

inline string env(const char *name, const string &fallback = "") {
    const char *v = getenv(name);
    return v ? v : fallback;
}

// All of S as a number, or nothing when it is something else or does not fit.
template <class T> std::optional<T> number(std::string_view s, int base = 10) {
    T v{};
    std::from_chars_result r{};
    if constexpr (std::integral<T>) r = std::from_chars(s.begin(), s.end(), v, base);
    else r = std::from_chars(s.begin(), s.end(), v);
    return r.ec == std::errc() && r.ptr == s.end() ? std::optional(v) : std::nullopt;
}

inline double env_seconds(const char *name, double fallback) {
    const auto v = number<double>(env(name));
    return v && *v >= 0 && *v < 1e9 ? *v : fallback;
}

inline double monotonic() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
inline double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

// When something has to be over, however many steps it takes.
class Deadline {
public:
    explicit Deadline(double seconds) : end(monotonic() + seconds) {}
    double left() const { return std::max(0.0, end - monotonic()); }
    bool over() const { return left() <= 0; }
    // Waits until FD has or takes something (POLLIN, POLLOUT) or is broken; false when that takes too long.
    bool wait(int fd, short what) const {
        for (;;) {
            pollfd p{fd, what, 0};
            const int n = poll(&p, 1, static_cast<int>(std::ceil(std::min(left(), 1e6) * 1000)));
            if (n > 0) return true;
            if (n < 0 && errno != EINTR) return false;
            if (over()) return errno = ETIMEDOUT, false;
        }
    }
private:
    double end;
};

// A descriptor, closed when its owner goes.
class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : own(fd) {}
    Fd(Fd &&other) noexcept : own(std::exchange(other.own, -1)) {}
    Fd &operator=(Fd &&other) noexcept {
        if (this != &other) reset(std::exchange(other.own, -1));
        return *this;
    }
    ~Fd() { reset(); }
    void reset(int next = -1) {
        if (own >= 0) ::close(own);
        own = next;
    }
    // For a file that was written: false, with errno, when the end of it did not reach the disk.
    bool close() { return !::close(std::exchange(own, -1)); }
    int get() const { return own; }
    explicit operator bool() const { return own >= 0; }
private:
    int own = -1;
};

struct CloseDir {
    void operator()(DIR *d) const { closedir(d); }
};
using Dir = std::unique_ptr<DIR, CloseDir>;

inline constexpr size_t MOST_READ = 16 << 20;

// The rest of a descriptor; nothing when it cannot be read or is more than MOST, or, for one that does not block, takes longer than UNTIL.
inline std::optional<string> read_all(int fd, size_t most = MOST_READ, const Deadline *until = nullptr) {
    string out;
    std::array<char, 1 << 14> buf;
    for (;;) {
        const ssize_t n = read(fd, buf.data(), buf.size());
        if (n < 0 && (errno == EINTR || (errno == EAGAIN && until && until->wait(fd, POLLIN)))) continue;
        if (n < 0 || out.size() > most || (until && until->over())) return std::nullopt;
        if (!n) return out;
        out.append(buf.data(), static_cast<size_t>(n));
    }
}

// O_NONBLOCK: a pipe in a file's place has nothing to say, and does not hold anybody up.
inline std::optional<string> read_file(const string &path) {
    const Fd fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    return fd ? read_all(fd.get()) : std::nullopt;
}

inline bool write_all(int fd, std::string_view text) {
    while (!text.empty()) {
        const ssize_t n = write(fd, text.data(), text.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        text.remove_prefix(static_cast<size_t>(n));
    }
    return true;
}

inline bool exists(const string &path) {
    struct stat st;
    return !stat(path.c_str(), &st);
}
inline bool is_dir(const string &path) {
    struct stat st;
    return !stat(path.c_str(), &st) && S_ISDIR(st.st_mode);
}

// Names in a folder, in the order the file system gives them; false when it cannot be read.
inline bool list_dir(const string &path, vector<string> &out) {
    const Dir d(opendir(path.c_str()));
    if (!d) return false;
    while (const dirent *e = readdir(d.get()))
        if (const std::string_view name = e->d_name; name != "." && name != "..") out.emplace_back(name);
    return true;
}
inline vector<string> list_dir(const string &path) {
    vector<string> out;
    list_dir(path, out);
    return out;
}

inline bool make_dirs(const string &path, mode_t mode = 0700) {
    if (path.empty() || is_dir(path)) return true;
    size_t at = path.rfind('/');
    if (at != string::npos && at) make_dirs(path.substr(0, at), 0777);
    return !mkdir(path.c_str(), mode) || is_dir(path);
}

// ---- the runtime folder -----------------------------------------------------------------------------------

inline string runtime_base() {
    string base = env("XDG_RUNTIME_DIR");
    return base.empty() ? "/run/user/" + std::to_string(getuid()) : base;
}
inline string runtime(const string &name = "") { return runtime_base() + "/entropy" + (name.empty() ? "" : "/" + name); }

// The object in PATH, or FALLBACK when it is missing, unreadable or not the same kind of thing.
inline Json read_json(const string &path, Json fallback = Json()) {
    auto text = read_file(path);
    if (!text) return fallback;
    auto data = Json::parse(*text);
    if (!data || (fallback.type != Json::Null && data->type != fallback.type)) return fallback;
    return *data;
}

// Written whole: readers see the old file or the new one. False, with errno, when it could not be done; the
// old file stays then.
inline bool write_json(const string &path, const Json &data) {
    size_t at = path.rfind('/');
    if (!make_dirs(at == string::npos ? "." : path.substr(0, at))) return false;
    const string tmp = path + "." + std::to_string(getpid()) + ".tmp", body = data.dump(false, true);
    Fd fd(open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666));
    if (!fd) return false;
    if (write_all(fd.get(), body) && fd.close() && !rename(tmp.c_str(), path.c_str())) return true;
    const int err = errno;
    unlink(tmp.c_str());
    errno = err;
    return false;
}

// ---- processes --------------------------------------------------------------------------------------------

// What stands between the spaces of S, at most MOST of it. It looks at S, which has to outlive it.
inline vector<std::string_view> words(std::string_view s, size_t most = SIZE_MAX) {
    constexpr const char *SPACE = " \t\r\n\v\f";
    vector<std::string_view> out;
    for (size_t i = 0; out.size() < most && (i = s.find_first_not_of(SPACE, i)) != s.npos;) {
        const size_t end = std::min(s.find_first_of(SPACE, i), s.size());
        out.push_back(s.substr(i, end - i));
        i = end;
    }
    return out;
}

namespace proc {

inline const string &root() {
    static const string r = env("ENTROPY_PROC", "/proc");
    return r;
}
inline string path(int pid, const char *name) { return root() + "/" + std::to_string(pid) + "/" + name; }
inline string raw(int pid, const char *name) { return read_file(path(pid, name)).value_or(""); }

struct Stat {
    string comm;
    int ppid;
    long ticks, start;
};

// Empty when the process is gone or a zombie.
inline std::optional<Stat> stat(long pid) {
    if (pid < 0 || pid > 1 << 30) return std::nullopt;
    const string s = raw(static_cast<int>(pid), "stat");
    size_t open = s.find('('), end = s.rfind(')');
    if (end == string::npos || end + 2 > s.size()) return std::nullopt;
    const vector<std::string_view> f = words(std::string_view(s).substr(end + 2), 20);
    if (f.size() < 20 || f[0] == "Z" || f[0] == "X") return std::nullopt;
    const auto num = [&](size_t k) { return std::clamp(number<long>(f[k]).value_or(0), 0L, LONG_MAX / 4); };
    return Stat{open == string::npos || open >= end ? "" : s.substr(open + 1, end - open - 1),
                static_cast<int>(std::min(num(1), 1L << 30)), num(11) + num(12), num(19)};
}

inline vector<string> split_nul(const string &s) {
    vector<string> out;
    for (size_t i = 0; i < s.size();) {
        size_t end = s.find('\0', i);
        if (end == string::npos) end = s.size();
        if (end > i) out.push_back(s.substr(i, end - i));
        i = end + 1;
    }
    return out;
}
inline vector<string> argv(int pid) { return split_nul(raw(pid, "cmdline")); }

inline std::map<string, string> environ_of(int pid) {
    std::map<string, string> out;
    for (const string &e : split_nul(raw(pid, "environ"))) {
        size_t eq = e.find('=');
        out[e.substr(0, eq)] = eq == string::npos ? "" : e.substr(eq + 1);
    }
    return out;
}

inline string link(int pid, const char *name) {
    string out(4096, '\0');
    const ssize_t n = readlink(path(pid, name).c_str(), out.data(), out.size());
    if (n < 0) return "";
    out.resize(static_cast<size_t>(n));
    if (out.ends_with(" (deleted)")) out.resize(out.size() - 10);
    return out;
}

// The systemd unit a process sits in, such as pipewire.service.
inline string unit_of(int pid) {
    string s = raw(pid, "cgroup");
    while (!s.empty() && isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    for (size_t end = s.size();;) {
        size_t at = end ? s.rfind('/', end - 1) : string::npos;
        size_t from = at == string::npos ? 0 : at + 1;
        string part = s.substr(from, end - from);
        if (part.ends_with(".service") || part.ends_with(".scope")) return part;
        if (at == string::npos) return "";
        end = at;
    }
}

inline vector<int> pids() {
    vector<int> out;
    for (const string &d : list_dir(root()))
        if (const auto pid = number<int>(d); pid && *pid >= 0 && d.size() < 10) out.push_back(*pid);
    return out;
}

inline bool mine(int pid) {
    struct ::stat st;
    return !::stat((root() + "/" + std::to_string(pid)).c_str(), &st) && st.st_uid == getuid();
}

struct Parent {
    int pid;
    string comm;
    vector<string> args;
};

// The parents of a process, nearest first.
inline vector<Parent> ancestors(int pid, size_t limit = 12) {
    vector<Parent> out;
    auto s = stat(pid);
    while (s && s->ppid > 1 && out.size() < limit) {
        int parent = s->ppid;
        s = stat(parent);
        if (s) out.push_back({parent, s->comm, argv(parent)});
    }
    return out;
}

}

// The time as files give it.
inline long wall_seconds() { return static_cast<long>(wall()); }
// The process a file names, or -1 for a number that cannot be one.
inline int pid_of(const Json &v) {
    const long n = v.integer();
    return n > 0 && n <= 1 << 30 ? static_cast<int>(n) : -1;
}

// File name of a Unix or Windows path.
inline string base(const string &path) {
    size_t at = path.find_last_of("/\\");
    return at == string::npos ? path : path.substr(at + 1);
}
inline string lower(string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return s;
}
template <class C, class V> bool in(const C &set, const V &v) { return std::find(std::begin(set), std::end(set), v) != std::end(set); }
inline bool digits(const string &s) { return !s.empty() && s.find_first_not_of("0123456789") == string::npos; }
