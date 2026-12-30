// Author: etonedemid
// Which coding agents are running, and whether each one is working or waiting for you. Claude Code tells us
// through its hooks (agents-hook writes agents.d/*.json). The others are found by process and their state is
// guessed from the processor time they and their children use.
#include "warden.hpp"
#include <span>
#include <cstring>

namespace {

constexpr double BUSY = 0.04;   // this share of one core means working
constexpr double HOLD = 12;     // and it keeps meaning that for this long, since a turn has quiet stretches
const double HZ = static_cast<double>(sysconf(_SC_CLK_TCK));        // what the kernel counts processor time in

// Where a program that runs scripts has the script's name, else 0. Hermes starts as "python -m hermes_cli.main".
size_t script_at(const string &head, const vector<string> &args) {
    const bool python = head.starts_with("python");
    const size_t at = python && args.size() > 1 && args[1] == "-m" ? 2 : 1;
    return (python || head == "node" || head == "bun" || head == "deno") && args.size() > at ? at : 0;
}

// codex, hermes, opencode, pi or qwen for an interactive agent process, else "".
string tool_of(const string &comm, const vector<string> &args) {
    const string head = args.empty() ? comm : base(args[0]);
    const size_t at = script_at(head, args);
    const string script = at ? args[at] : "";
    string tool;
    for (const char *t : {"codex", "hermes", "opencode", "pi", "qwen"})
        if (comm == t || head == t || base(script) == t || base(script) == string(t) + ".js") {
            tool = t;
            break;
        }
    if (tool.empty()) {
        if (script.find("pi-coding-agent") != string::npos) tool = "pi";
        else if (script.find("qwen-code") != string::npos) tool = "qwen";
        else if (script == "hermes_cli.main") tool = "hermes";
        else return "";
    }
    // Background servers of the same programs are not sessions.
    const size_t rest = at + 1;
    if (args.size() > rest)
        for (const char *s : {"serve", "service", "web", "app-server", "mcp-server", "mcp", "auth", "update", "gateway", "dashboard", "cron"})
            if (args[rest] == s) return "";
    return tool;
}

// A process and everything under it, from the kernel's lists of children.
std::map<int, proc::Stat> tree(int root) {
    std::map<int, proc::Stat> out;
    vector<int> todo = {root};
    while (!todo.empty()) {
        const int p = todo.back();
        todo.pop_back();
        const auto s = proc::stat(p);
        if (!s || out.contains(p)) continue;
        out.emplace(p, *s);
        const string tasks = proc::path(p, "task");
        for (const string &thread : list_dir(tasks)) {
            auto text = read_file(tasks + "/" + thread + "/children");
            if (!text) break;
            for (const std::string_view child : words(*text)) todo.push_back(number<int>(child).value_or(-1));
        }
    }
    return out;
}

string project(string cwd) {
    while (!cwd.empty() && cwd.back() == '/') cwd.pop_back();
    cwd = base(cwd);
    return cwd.empty() ? "/" : cwd;
}

}

Agents::Agents() {
    make_dirs(dir);
    const string uptime = read_file(proc::root() + "/uptime").value_or("");
    const auto up = number<double>(std::string_view(uptime).substr(0, uptime.find(' ')));
    boot = up ? wall() - *up : 0;
}

void Agents::scan() {
    before.add(news);
    const std::set<int> look_at = before.with(found);
    before = std::exchange(news, {.all = false, .pids = {}});
    found.clear();
    for (int pid : look_at) {
        auto s = proc::stat(pid);
        if (!s || s->comm == "claude" || !proc::mine(pid)) continue;
        const string tool = tool_of(s->comm, proc::argv(pid));
        if (!tool.empty()) found[pid] = {tool, s->start};
    }
    for (auto &[pid, what] : found) {
        const auto &[tool, start] = what;
        // A wrapper and the program it starts are one session: keep the outer one.
        bool inner = false;
        for (auto &a : proc::ancestors(pid)) inner |= found.contains(a.pid) && found[a.pid].first == tool;
        if (inner) continue;
        auto old = guessed.find(pid);
        if (old == guessed.end() || old->second.start != start) {
            Guess g;
            g.tool = tool;
            g.cwd = proc::link(pid, "cwd");
            g.project = project(g.cwd);
            g.since = wall_seconds();
            g.start = start;
            guessed[pid] = g;
            // Claude Code and opencode ask for their checkpoint themselves. One for each project in ten minutes, however often this asks.
            const double age = wall() - boot - static_cast<double>(start) / HZ;
            if ((tool == "pi" || tool == "hermes") && age < 60 && !g.cwd.empty() && proc::root() == "/proc")
                launch({"/usr/lib/entropy/entropy-py", "reverse", "mark", "--agent", tool == "pi" ? "Pi" : "Hermes", "--path", g.cwd});
        }
    }
    std::erase_if(guessed, [&](auto &g) { return !found.contains(g.first); });
}

void Agents::sample() {
    const double now = monotonic();
    for (auto it = guessed.begin(); it != guessed.end();) {
        const int pid = it->first;
        Guess &g = it->second;
        auto procs = tree(pid);
        if (!procs.contains(pid) || procs[pid].start != g.start) {
            it = guessed.erase(it);
            continue;
        }
        std::map<int, long> ticks;
        for (auto &[p, s] : procs) ticks[p] = s.ticks;
        if (g.sampled && now - g.at >= 1) {
            long used = 0;
            for (auto &[p, t] : ticks) used += t - (g.ticks.contains(p) ? g.ticks[p] : t);
            if (static_cast<double>(used) / HZ / (now - g.at) > BUSY) g.busy = now;
        }
        if (!g.sampled || now - g.at >= 1) g.ticks = ticks, g.at = now, g.sampled = true;
        const string state = g.busy > 0 && now - g.busy < HOLD ? "working" : "idle";
        if (state != g.state) g.state = state, g.since = wall_seconds();
        ++it;
    }
}

static const string SLICE = AGENTS_SLICE;
bool Agents::in_slice(int pid) { return proc::raw(pid, "cgroup").find("/" + SLICE + "/") != string::npos; }

// Everything that goes by such a name counts, also what is no session: a background server or the program inside a wrapper.
bool Agents::itself(int pid, const string &comm) const {
    if (comm == "claude" || found.contains(pid) || guessed.contains(pid)) return true;
    for (const Json &s : written.items)
        if (pid_of(s["pid"]) == pid) return true;
    const vector<string> args = proc::argv(pid);
    const string head = args.empty() ? comm : base(args[0]);
    const size_t at = script_at(head, args);
    const string script = at ? args[at] : "";
    for (const string &name : {comm, head, base(script)})
        for (const char *t : {"claude", "codex", "hermes", "opencode", "pi", "qwen"})
            if (name == t || name == string(t) + ".js") return true;
    return script.find("pi-coding-agent") != string::npos || script.find("qwen-code") != string::npos || script == "hermes_cli.main";
}

// When the memory of the whole computer is used up at once, the kernel ends the program with the most points: one for each page, and these,
// thousandths of all memory, on top. What an agent starts later has them from it. Everybody may raise them for programs of their own.
constexpr int OWNERS = 200, AGENTS = 800;

// TO is one of these two.
static void points(int pid, int to) {
    const string path = proc::path(pid, "oom_score_adj");
    const string text = read_file(path).value_or("");
    const auto has = words(text, 1);
    const auto n = has.empty() ? std::nullopt : number<int>(has.front());
    if (!n || (to == AGENTS ? *n >= AGENTS : *n != AGENTS) || !proc::mine(pid)) return;
    const Fd fd(open(path.c_str(), O_WRONLY | O_CLOEXEC));
    if (fd) (void)write_all(fd.get(), std::to_string(to));
}
void Agents::spare(int pid) {
    if (!in_slice(pid)) return;
    for (const auto &[p, _] : tree(pid)) points(p, OWNERS);
}

// The kernel then ends the agent's biggest program instead of the owner's, and only when agents together take too much. Asked once for
// each agent: one that cannot be moved goes on as it was.
void Agents::share(int pid) {
    const auto s = proc::stat(pid);
    if (!s || !proc::mine(pid)) return;
    if (const auto old = shared.find(pid); old != shared.end() && old->second == s->start) return;
    vector<int> pids;
    for (const auto &[p, _] : tree(pid))
        if (proc::mine(p)) pids.push_back(p);
    for (const int p : pids) points(p, AGENTS);
    // A service keeps its own: systemd has to find what it started.
    if (in_slice(pid) || proc::unit_of(pid).ends_with(".service")) {
        shared[pid] = s->start;
        return;
    }
    limit(pid, s->start, pids);
}

// Whether an agent started it: something above it is in the agents' slice.
static bool of_an_agent(int pid) {
    auto s = proc::stat(pid);
    for (int steps = 0; s && s->ppid > 1 && steps < 40; ++steps) {
        if (Agents::in_slice(s->ppid)) return true;
        s = proc::stat(s->ppid);
    }
    return false;
}

// A browser puts itself into a scope that carries its own number, app-org.chromium.Chromium-4711.scope, and is out of the limit then.
// Browsers that an agent starts for tests can fill the memory that way, and the system then ends the person's programs. What one used until
// it is back is never counted, so this has to be soon. A scope that somebody made around a program has another name and stays: it may have a
// smaller limit.
string Agents::scopes() {
    const string uid = std::to_string(getuid());
    return env("ENTROPY_CGROUP", "/sys/fs/cgroup") + "/user.slice/user-" + uid + ".slice/user@" + uid + ".service/app.slice";
}

bool Agents::take_back() {
    constexpr int DONE = 3;
    bool again = false;
    const string apps = scopes();
    std::map<string, int> there;
    const auto look = [&](const string &folder, const string &unit) {
        const bool ran = unit.starts_with("run-");      // systemd-run --scope
        if ((!ran && !unit.starts_with("app-")) || !unit.ends_with(".scope")) return;
        const auto known = looked_at.find(unit);
        int tries = known == looked_at.end() ? 0 : known->second;
        if (tries < DONE) {
            const std::string_view name = std::string_view(unit).substr(0, unit.size() - std::string_view(".scope").size());
            auto owner = number<int>(name.substr(name.rfind('-') + 1));
            vector<int> pids;
            for (const std::string_view word : words(read_file(folder + "/" + unit + "/cgroup.procs").value_or("")))
                if (const auto p = number<int>(word); p && proc::mine(*p)) pids.push_back(*p);
            if (pids.empty()) {     // systemd has not moved it in yet, or nothing in it is ours to move: a few looks, counted below zero
                there[unit] = std::max(std::min(tries, 0) - 1, -DONE - 1);
                again |= there[unit] >= -DONE;
                return;
            }
            tries = std::max(tries, 0);
            const auto first = proc::stat(pids.front());
            if (ran) {      // one with a limit of its own stays where it is
                const auto free = [&](const char *file) { return read_file(folder + "/" + unit + "/" + file).value_or("").starts_with("max"); };
                owner = free("memory.max") && free("memory.high") ? std::optional(pids.front()) : std::nullopt;
            }
            if (!owner || !of_an_agent(*owner)) tries = DONE;
            else if (first) limit(pids.front(), first->start, pids), ++tries;      // what it started meanwhile comes with the next look
            again |= tries < DONE;
        }
        there[unit] = tries;
    };
    for (const string &name : list_dir(apps)) {
        look(apps, name);
        if (name.starts_with("app-") && name.ends_with(".slice") && name != SLICE)
            for (const string &unit : list_dir(apps + "/" + name)) look(apps + "/" + name, unit);
    }
    looked_at = std::move(there);
    return again;
}

// Asks systemd to move programs into a new scope in the agents' slice. systemd-oomd may end it, the agent with its test, when they stand
// still for want of memory for ten seconds. The guard is there before that (guard.cpp). An agent must not be exempt (ManagedOOMPreference):
// the app.slice around it is watched too, and then it is a program of the owner's that ends for what the agents do.
void Agents::limit(int pid, long start, const vector<int> &programs) {
    std::erase_if(shared, [](const auto &a) { return !proc::stat(a.first); });
    shared[pid] = start;
    vector<string> pids;
    for (const int p : std::span(programs).first(std::min<size_t>(programs.size(), 500))) pids.push_back(std::to_string(p));
    vector<string> ask = {"busctl", "--user", "--quiet", "--timeout=3", "call", "org.freedesktop.systemd1", "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager",
                          "StartTransientUnit", "ssa(sv)a(sa(sv))", "agent-" + std::to_string(pid) + "-" + std::to_string(start) + ".scope", "fail", "4",
                          "Description", "s", "A coding agent", "Slice", "s", SLICE, "OOMPolicy", "s", "continue",
                          "PIDs", "au", std::to_string(pids.size())};
    ask.insert(ask.end(), pids.begin(), pids.end());
    ask.push_back("0");
    send_off(ask, true);        // the guard cannot wait for it, and busctl says what is wrong itself
}

// The session in a file a hook wrote; null when its process is gone. Half a file must not stop the warden, so what it counts on
// has to be there.
static Json session_in(const string &path) {
    const Json s = read_json(path, Json::object());
    const auto p = s["pid"].is_int() ? proc::stat(s["pid"].integer()) : std::nullopt;
    return p && s["start"].is_number() && s["start"].integer() == p->start && s["id"].is_string() && s["since"].is_int() ? s : Json();
}

// The sessions the hooks wrote, dropping those whose process is gone.
Json Agents::hooked() const {
    Json out = Json::array();
    for (const string &name : list_dir(dir)) {
        if (name.starts_with(".") || !name.ends_with(".json")) continue;
        const string path = dir + "/" + name, aside = dir + "/.gone-" + name;
        Json s = session_in(path);
        // A hook may have put a new file there since. So the file is taken aside and looked at once more before it is deleted.
        if (!s.truthy() && !rename(path.c_str(), aside.c_str())) {
            s = session_in(aside);
            if (!s.truthy() || renameat2(AT_FDCWD, aside.c_str(), AT_FDCWD, path.c_str(), RENAME_NOREPLACE)) unlink(aside.c_str());
        }
        if (s.truthy()) out.push(s);
    }
    return out;
}

// After you allow a tool no hook fires until it ends. A new process that stays says it is running.
long Agents::resumed(const Json &s) {
    const long since = s["since"].integer();
    const int pid = pid_of(s["pid"]);
    Approval &old = approved.try_emplace(s["id"].text, Approval{since, {}, 0}).first->second;
    if (old.since != since) old = {since, {}, 0};
    if (!old.started) {
        const double after = (static_cast<double>(since) + 2 - boot) * HZ;
        std::set<int> fresh;
        for (auto &[p, st] : tree(pid))
            if (p != pid && static_cast<double>(st.start) > after) fresh.insert(p);
        const bool stayed = std::any_of(fresh.begin(), fresh.end(), [&](int p) { return old.seen.contains(p); });
        old.seen = fresh;
        old.started = stayed ? wall_seconds() : 0;
    }
    return old.started;
}

void Agents::publish() {
    vector<Json> sessions;
    asking = false;
    const Json from_hooks = hooked();
    std::erase_if(approved, [&](const auto &a) {
        return std::ranges::none_of(from_hooks.items, [&](const Json &s) { return s["id"].text == a.first; });
    });
    for (const Json &s : from_hooks.items) {
        auto or_else = [&](const char *key, Json fallback) { return s.find(key) ? s[key] : fallback; };
        Json state = or_else("state", "idle"), since = or_else("since", 0);
        if (state.is_string() && state.text == "waiting" && s["why"].is_string() && s["why"].text == "permission") {
            if (long started = resumed(s)) state = "working", since = started;
            else asking = true;
        }
        Json out = Json::object();
        out.set("id", s["id"]);
        out.set("tool", or_else("tool", "claude"));
        out.set("project", or_else("project", ""));
        out.set("cwd", or_else("cwd", ""));
        out.set("state", state);
        out.set("since", since);
        out.set("pid", s["pid"]);
        sessions.push_back(out);
        share(pid_of(s["pid"]));
    }
    for (auto &[pid, g] : guessed) {
        Json out = Json::object();
        out.set("id", g.tool + "-" + std::to_string(pid));
        out.set("tool", g.tool);
        out.set("project", g.project);
        out.set("cwd", g.cwd);
        out.set("state", g.state);
        out.set("since", g.since);
        out.set("pid", pid);
        sessions.push_back(out);
        share(pid);
    }
    std::stable_sort(sessions.begin(), sessions.end(), [](const Json &a, const Json &b) {
        const string x = a["tool"].str(), y = b["tool"].str();
        return x != y ? x < y : a["id"].str() < b["id"].str();
    });
    Json list = Json::array();
    list.items = std::move(sessions);
    if (written.type != Json::Null && list == written) return;
    Json file = Json::object();
    file.set("version", 1);
    file.set("sessions", list);
    if (write_json(runtime("agents.json"), file)) written = list;
    else fprintf(stderr, "cannot write %s: %s\n", runtime("agents.json").c_str(), strerror(errno));
}

double Agents::interval() const {
    if (asking) return 2;
    return guessed.empty() ? 0 : 4;
}
