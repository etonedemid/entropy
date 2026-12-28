// Author: etonedemid
// agents-hook: Claude Code calls this from the hooks in /etc/claude-code at every step. It writes one small file
// per session into the runtime folder, which entropyd turns into agents.json. It exits 0, and prints only when the screen
// was locked or unlocked since the agent last heard of it: a lock stops no agent, but its windows are out of sight then.
#include "sys.hpp"
#include <array>
#include <sys/socket.h>
#include <sys/un.h>

namespace {

struct Quit {};

// A path of the project may hold a backslash, so base() is not for it.
string last_part(const string &path) { return path.substr(path.rfind('/') + 1); }

struct Proc { string name; int parent; long start; };

// The hook gives up in silence when a process above it vanishes while it looks.
Proc parent_of(int pid) {
    const auto s = read_file("/proc/" + std::to_string(pid) + "/stat");
    if (!s) throw Quit{};
    const size_t open = s->find('('), close = s->rfind(')');
    if (open == string::npos || close == string::npos || close + 2 > s->size()) throw Quit{};
    const auto rest = words(std::string_view(*s).substr(close + 2), 20);
    if (rest.size() < 20) throw Quit{};
    return {s->substr(open + 1, close - open - 1), number<int>(rest[1]).value_or(0), number<long>(rest[19]).value_or(0)};
}

struct Found { int pid; long start; };

// (pid, start) of the Claude Code process above us.
Found claude() {
    int pid = getppid();
    std::optional<Found> fallback;
    for (int i = 0; i < 8 && pid > 1; i++) {
        const Proc p = parent_of(pid);
        const auto line = read_file("/proc/" + std::to_string(pid) + "/cmdline");
        if (!line) throw Quit{};
        const string head = line->substr(0, line->find('\0'));
        if (p.name == "claude" || last_part(head) == "claude" || head.find("/claude-code/") != string::npos) return {pid, p.start};
        bool shell = false;
        for (const char *n : {"sh", "bash", "dash", "zsh", "fish", "env", "timeout"}) shell |= p.name == n;
        if (!fallback && !shell) fallback = Found{pid, p.start};
        pid = p.parent;
    }
    if (const auto hint = number<int>(env("CLAUDE_PID")); hint && *hint > 0 && exists("/proc/" + std::to_string(*hint)))
        return {*hint, parent_of(*hint).start};
    if (fallback) return *fallback;
    return {getppid(), parent_of(getppid()).start};
}

// str(), then only letters, digits, - and _, at most 80 of them: the id becomes part of a file name.
string clean_id(const Json &v) {
    string raw = v.type == Json::Null ? "None" : v.type == Json::Bool ? (v.flag ? "True" : "False") : v.str(), out;
    int kept = 0;
    for (size_t i = 0; i < raw.size() && kept < 80;) {
        long p = utf8_next(raw, i);
        if ((p < 0x80 && (isalnum(static_cast<int>(p)) || p == '-' || p == '_')) || (p >= 0x400 && p < 0x482) || (p >= 0x48a && p < 0x530))
            utf8_put(out, p), kept++;
    }
    return out;
}

// ---- the locked screen ------------------------------------------------------------------------------------

const char *LOCKED =
    "Entropy: the screen is locked, by the owner or because nobody was there. Nothing is stopped: keep working, and do not wait or ask because of it. "
    "The desktop is behind the lock screen until it is unlocked, so for anything graphical continue offscreen:\n"
    "- Windows on the desktop stop drawing once the display is off, so a program that waits for its next frame may hang. A screenshot "
    "of the desktop shows only the lock screen, or never returns.\n"
    "- Send no keys, typing or clicks to the desktop (uinput, wtype, ydotool): they go into the password field and can lock the account.\n"
    "- Use the program's own headless or hidden-window mode if it has one. Otherwise: "
    "env -u WAYLAND_DISPLAY -u DISPLAY gamescope --backend headless -W 1920 -H 1080 -- PROGRAM, and from inside it "
    "gamescopectl screenshot /full/path.png. For several windows: env -u WAYLAND_DISPLAY -u DISPLAY WLR_BACKENDS=headless "
    "WLR_LIBINPUT_NO_DEVICES=1 sway --unsupported-gpu, then grim with the WAYLAND_DISPLAY it made.\n"
    "- Move graphical work that is already running on the desktop if it hangs or needs a picture; leave everything else as it is.\n"
    "Never unlock, stop or get around the lock. You are told when the screen is open again.";
const char *OPEN = "Entropy: the screen is unlocked again. Windows, screenshots and input on the desktop work as before.";

// What the desktop with this socket says; nothing when it does not answer at once.
std::optional<bool> ask_locked(const string &path) {
    const Deadline until(0.3);
    sockaddr_un to{};
    to.sun_family = AF_UNIX;
    if (path.size() >= sizeof to.sun_path) return std::nullopt;
    path.copy(to.sun_path, path.size());
    const Fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!fd) return std::nullopt;
    while (connect(fd.get(), reinterpret_cast<const sockaddr *>(&to), sizeof to)) {
        if ((errno != EAGAIN && errno != EINTR) || until.over()) return std::nullopt;
        usleep(5000);       // others are being answered
    }
    constexpr std::string_view question = "j/locked";
    if (send(fd.get(), question.data(), question.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(question.size())) return std::nullopt;
    const auto answer = read_all(fd.get(), 1 << 16, &until);
    const auto told = answer ? Json::parse(*answer) : std::nullopt;
    if (!told || !told->is_object() || (*told)["locked"].type != Json::Bool) return std::nullopt;
    return (*told)["locked"].flag;
}

std::optional<bool> screen_locked() {
    const string folder = runtime_base() + "/hypr/", mine = env("HYPRLAND_INSTANCE_SIGNATURE");
    if (!mine.empty() && mine.find('/') == string::npos)
        if (auto now = ask_locked(folder + mine + "/.socket.sock")) return now;
    // Started before this desktop, or outside of it.
    const Deadline until(0.6);      // folders of desktops that have gone answer at once, but one that hangs does not
    std::optional<bool> found;
    for (const string &name : list_dir(folder))
        if (!name.starts_with('.') && !found && !until.over()) found = ask_locked(folder + name + "/.socket.sock");
    return found;
}

// An agent takes the screen for open until told otherwise: told/SESSION[.HELPER] is there while it knows of a lock.
void tell(const Json &data) {
    const Json &event_value = data["hook_event_name"];
    const string event = event_value.is_string() ? event_value.text : "", sid = clean_id(data["session_id"]);
    const string folder = runtime("told");
    if (event == "SessionEnd") {
        for (const string &name : list_dir(folder))
            if (name == sid || name.starts_with(sid + ".")) unlink((folder + "/" + name).c_str());
        return;
    }
    // The events whose answer reaches the agent.
    if (event != "SessionStart" && event != "UserPromptSubmit" && event != "PostToolUse" && event != "PostToolUseFailure") return;
    auto locked = screen_locked();
    if (!locked) return;
    const string mark = folder + "/" + sid + (data["agent_id"].is_string() ? "." + clean_id(data["agent_id"]) : "");
    if (*locked) {
        if (!make_dirs(folder)) throw Quit{};
        const Fd first(open(mark.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));  // of several tools at once, one says it
        if (!first && (errno != EEXIST || event != "SessionStart")) return;             // a shortened conversation may have lost it
    } else if (unlink(mark.c_str())) return;
    Json inner = Json::object(), out = Json::object();
    inner.set("hookEventName", event);
    inner.set("additionalContext", *locked ? LOCKED : OPEN);
    out.set("hookSpecificOutput", inner);
    write_all(1, out.dump(false, false) + "\n");
}

// ---- what the agent is doing ------------------------------------------------------------------------------

void note(const Json &data) {
    const Json *event_value = data.find("hook_event_name"), *id_value = data.find("session_id");
    if (!event_value || !id_value) return;
    const string event = event_value->is_string() ? event_value->text : "";
    const string sid = clean_id(*id_value);

    const string folder = runtime("agents.d"), path = folder + "/claude-" + sid + ".json";

    auto is = [](const Json &v, const char *s) { return v.is_string() && v.text == s; };
    string state, why;
    bool asks = is(data["tool_name"], "AskUserQuestion") || is(data["tool_name"], "ExitPlanMode");
    bool tool_event = event == "PreToolUse" || event == "PostToolUse" || event == "PostToolUseFailure";
    if (event == "SessionStart") {
        if (!(is(data["source"], "compact") && exists(path))) state = "idle";
    } else if (event == "UserPromptSubmit" || event == "PostToolUse" || event == "PostToolUseFailure") {
        state = "working";
    } else if (event == "PreToolUse") {
        state = asks ? "waiting" : "working";
        if (asks) why = "question";
    } else if (event == "PermissionRequest") {
        state = "waiting";
        why = asks ? "question" : "permission";
    } else if (event == "Notification") {
        const Json &kind = data["notification_type"];
        if (is(kind, "permission_prompt")) state = "waiting", why = "permission";
        else if (is(kind, "elicitation_dialog") || is(kind, "elicitation_url_dialog") || is(kind, "agent_needs_input"))
            state = "waiting", why = "question";
        else if (is(kind, "idle_prompt")) state = "idle";
    } else if (event == "Stop" || event == "Interrupt") {
        state = "idle";
    } else if (event == "StopFailure") {
        state = "waiting";
        why = "error";
    } else if (event == "SessionEnd") {
        unlink(path.c_str());
    }
    if (state.empty()) return;

    // A file without what a session has is as good as none: it gets written over.
    std::optional<Json> old;
    if (auto text = read_file(path)) old = Json::parse(*text);
    if (old && !(old->is_object() && old->find("state") && old->find("since") && old->find("pid") && old->find("start"))) old.reset();

    // A notification may repeat or lag behind: it never turns a question into something else,
    // and "idle for a minute" only ends a turn whose Stop went missing.
    // One subagent working on does not answer what another one, or the main agent, still waits for.
    if (old && tool_event && is((*old)["state"], "waiting") && !((*old)["agent"] == data["agent_id"])) return;
    if (old && event == "Notification") {
        if (state == "idle" && !is((*old)["state"], "working")) return;
        if (state == "waiting" && is((*old)["state"], "waiting")) return;
    }
    const Json why_value = why.empty() ? Json() : Json(why);
    bool same = old && is((*old)["state"], state.c_str()) && (*old)["why"] == why_value;
    if (event != "SessionStart" && same) return;

    bool keep = old && event != "SessionStart" && exists("/proc/" + (*old)["pid"].str());
    Json pid, start;
    if (keep) pid = (*old)["pid"], start = (*old)["start"];
    else {
        const Found f = claude();
        pid = f.pid, start = f.start;
    }
    string cwd = data["cwd"].is_string() ? data["cwd"].text : "";
    if (cwd.empty()) {
        std::array<char, 4096> here;
        if (!getcwd(here.data(), here.size())) return;
        cwd = here.data();
    }
    string root = env("CLAUDE_PROJECT_DIR");
    if (root.empty()) root = cwd;
    while (!root.empty() && root.back() == '/') root.pop_back();
    string project = last_part(root);
    if (project.empty()) project = "/";

    if (!make_dirs(folder)) throw Quit{};
    Json out = Json::object();
    out.set("id", sid);
    out.set("tool", "claude");
    out.set("project", project);
    out.set("cwd", cwd);
    out.set("state", state);
    out.set("why", why_value);
    out.set("since", old && is((*old)["state"], state.c_str()) ? (*old)["since"] : Json(wall_seconds()));
    out.set("pid", pid);
    out.set("start", start);
    out.set("agent", data["agent_id"]);
    const string tmp = folder + "/." + sid + "." + std::to_string(getpid()), body = out.dump(true, false);
    Fd fd(open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666));
    if (!fd) return;
    if (!write_all(fd.get(), body) || !fd.close() || rename(tmp.c_str(), path.c_str())) {
        unlink(tmp.c_str());                // a full disk leaves the last whole file in place
        return;
    }

    const Json &source = data["source"];
    if (event != "SessionStart" || !(is(source, "clear") || is(source, "resume"))) return;
    // The same process carries on under a new session id.
    for (const string &name : list_dir(folder)) {
        const string other = folder + "/" + name;
        if (!name.starts_with("claude-") || other == path) continue;
        auto text = read_file(other);
        auto found = text ? Json::parse(*text) : std::nullopt;
        if (found && found->find("pid") && (*found)["pid"] == pid) unlink(other.c_str());
    }
}

}

int main() {
    // What a tool gave or got can be many megabytes. It is checked and not kept.
    std::optional<Json> data;
    try {
        if (const auto input = read_all(0, 64 << 20))
            data = Json::parse(*input, {"hook_event_name", "session_id", "agent_id", "tool_name", "source", "notification_type", "cwd"});
    } catch (...) {
    }
    if (!data || !data->is_object() || !data->find("hook_event_name") || !data->find("session_id")) _exit(0);
    for (auto step : {note, tell}) {
        try {
            step(*data);
        } catch (...) {
        }
    }
    _exit(0);
}
