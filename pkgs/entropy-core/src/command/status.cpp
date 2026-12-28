// Author: etonedemid
#include "status.hpp"
#include <ranges>
#include <sys/statvfs.h>
#include <sys/utsname.h>

namespace command {
namespace {

std::string runtime(std::string_view name) {
    std::string base = variable("XDG_RUNTIME_DIR").value_or("");
    if (base.empty()) base = "/run/user/" + std::to_string(::getuid());
    return base + "/entropy/" + std::string(name);
}

// The warden's program answers, whether or not its service runs.
Asked warden(std::vector<std::string> more = {}) {
    std::vector<std::string> words{std::string(library) + "/entropyd", "gpu", "--json"};
    words.insert(words.end(), more.begin(), more.end());
    return Asked(std::move(words), std::chrono::seconds(60), {});
}
// What it said; an error is Python's to explain.
Json card(Asked &asked) {
    const Answer answer = asked.hear();
    auto found = answer.text.size() < (1U << 18U) ? json_of(answer.text) : std::nullopt;
    if (!found || !found->is_object() || found->find("error")) hand_over();
    return *std::move(found);
}

// Is the process there, and not a zombie?
bool is_running(const Json &pid) {
    static const std::string proc = variable("ENTROPY_PROC").value_or("/proc");
    if (pid.type != Json::Number) return false;             // True is a number in Python, and no process
    auto stat = read_file(proc + "/" + pid.text + "/stat", 1U << 16U);
    if (!stat) return false;
    const std::size_t end = stat->rfind(')');
    const std::string_view state = std::string_view(*stat).substr(std::min(stat->size(), (end == stat->npos ? 0 : end + 1) + 1));
    return !state.empty() && state.front() != 'Z' && state.front() != 'X';
}

Json agents() {
    Json out = Json::array();
    const Json all = object_in(runtime("agents.json"));
    const Json &sessions = all["sessions"];
    if (sessions.type != Json::Array) return out;
    for (const Json &one : sessions.items) {
        const Json &pid = one["pid"];
        if (!one.is_object() || !pid.is_int() || !is_running(pid)) continue;
        Json s = one;
        for (auto [name, otherwise] : {std::pair("tool", "agent"), std::pair("project", ""), std::pair("state", "idle")}) {
            const Json value = one[name];
            if (value.truthy() && !value.is_string()) hand_over();
            s.set(name, value.truthy() ? value : Json(otherwise));
        }
        const Json &since = one["since"];
        s.set("since", since.is_number() && std::fabs(since.num()) < 1e12 ? since.integer() : 0L);
        out.push(std::move(s));
    }
    return out;
}

Json system_now() {
    auto text = text_of("/etc/os-release");
    const auto names = must(settings_of(text));
    auto of = [&](std::string_view name, const char *otherwise) {
        auto it = names.find(name);
        return it == names.end() ? std::string(otherwise) : it->second;
    };
    utsname host{};
    struct statvfs disk{};
    const std::string up = text_of("/proc/uptime", 4096);
    auto seconds = number<long>(up.substr(0, up.find('.')));
    if (::uname(&host) || ::statvfs("/", &disk) || !seconds) hand_over();
    Json out = Json::object();
    out.set("name", of("NAME", "Linux"));
    out.set("version", of("VERSION_ID", ""));
    out.set("kernel", static_cast<const char *>(host.release));
    out.set("host", static_cast<const char *>(host.nodename));
    out.set("up", *seconds);
    auto last = updated();
    out.set("updated", last ? Json(*last) : Json());
    out.set("free", static_cast<long>(disk.f_bavail * disk.f_frsize));
    out.set("size", static_cast<long>(disk.f_blocks * disk.f_frsize));
    return out;
}

Json marks() {
    Json out = Json::object();
    const auto &found = every();
    out.set("count", static_cast<long>(found.size()));
    out.set("home", static_cast<long>(std::ranges::count(found, "home", &Point::scope)));
    out.set("last", found.empty() ? Json() : as_json(found.front()));
    out.set("used", used());
    out.set("limit", limits().home_gib << 30);
    return out;
}

std::string span(long s) {
    const long d = s / 86400, h = s % 86400 / 3600, m = s % 3600 / 60;
    if (d) return std::to_string(d) + "d " + std::to_string(h) + "h";
    if (h) return std::to_string(h) + "h " + (m < 10 ? "0" : "") + std::to_string(m) + "m";
    return std::to_string(m) + "m";
}
std::string gb(double mib) { return with_digits(mib / 1024, 1); }

void paint(Screen &screen, const Json &system, const Json &gpu, const Json &agents, const Json &marks, const std::vector<Finding> &found) {
    const long wide = std::clamp(screen.columns(), 50L, 110L);
    auto say = [&](std::string_view name, const std::string &text) {
        screen.line(std::string(Screen::pad) + std::string(name) + std::string(13 - name.size(), ' ') + text);
    };
    const std::string after = system["version"].text + "  " + system["host"].text;
    screen.title(system["name"].text, trim(after));
    screen.line();
    screen.head("system");
    const long last = system["updated"].integer();
    say("kernel", screen.pale(system["kernel"].text) + "  " + screen.dim("up " + span(system["up"].integer()) + (last ? ", updated " + ago(last) : "")));
    const double size = system["size"].num();
    say("disk", screen.meter(size > 0 ? 1 - system["free"].num() / size : 0) + " " + screen.pale(size_of(system["free"].num())) + " free");
    if (gpu["present"].truthy()) {
        const double used = amount(gpu["used"]), total = amount(gpu["total"]);
        say("card", screen.meter(used / std::max(1.0, total)) + " " + screen.pale(gb(used)) + " of " + gb(total) + " GB  " + screen.dim(clean(said(gpu["name"])) + ", " + said(gpu["temp"]) + " °C"));
        std::string big;
        std::size_t count = 0;
        for (const Json &h : gpu["holders"].items) {
            if (amount(h["mib"]) < 100 || said(h["kind"]) == "desktop" || ++count > 4) continue;
            big += (count > 1 ? ", " : "") + must(cut(said(h["label"]), 24)) + " " + gb(h["mib"].num());
        }
        if (count) say("", screen.dim("held by ") + big);
        if (gpu["game"]["running"].truthy()) {
            const Json &label = gpu["game"]["label"];
            say("game", screen.pale(must(cut(label.truthy() ? said(label) : "a game", 40))) + " is running");
        }
    }
    if (marks["count"].truthy()) {
        const Json &point = marks["last"];
        say("checkpoints", screen.pale(marks["count"].text) + ", the last one " + ago(point["time"].integer()) + "  " +
            screen.dim(must(cut(point["reason"].text, static_cast<std::size_t>(std::max(0L, wide - 56))))));
        if (marks["used"].integer() > 1L << 30) say("", screen.dim("holding " + size_of(marks["used"].num()) + " of " + size_of(marks["limit"].num())));
    } else say("checkpoints", screen.dim("none yet"));
    if (!agents.items.empty()) {
        screen.line();
        screen.head("agents");
    }
    for (const Json &a : agents.items | std::views::take(6)) {
        const std::string state = said(a["state"]), tool = said(a["tool"]);
        const bool waits = state == "waiting";
        const long since = a["since"].integer();
        const std::string mark = state == "working" ? screen.bad("[ **** ]") : waits ? screen.pale("[ WAIT ]") : screen.dim("[ IDLE ]");
        const std::string for_long = since ? " " + span(std::max(0L, static_cast<long>(now() - static_cast<double>(since)))) : "";
        screen.line(mark + " " + must(cut(a["project"].truthy() ? a["project"].text : tool, 28)) + "  " + screen.dim(clean(tool)) + "  " +
                    (waits ? screen.pale("waits for you") : screen.dim(clean(state))) + screen.dim(for_long));
    }
    if (agents.items.size() > 6) screen.line(screen.dim(std::string(Screen::pad) + "and " + std::to_string(agents.items.size() - 6) + " more"));
    screen.line();
    if (found.empty()) { screen.done("nothing needs attention"); return; }
    screen.head("needs attention");
    for (const auto &[level, what, fix] : found) {
        screen.log(level == "bad" ? screen.pale("[FAILED]") : screen.pale("[ WARN ]"), clean(what));
        if (!fix.empty()) screen.note(fix);
    }
}

}

int tell_status(Screen &screen, bool json) {
    Asked asked = warden({"--last"});
    Checks checks;
    const Json system = system_now();
    const std::vector<Finding> found = checks.look();
    const Json gpu = card(asked), sessions = agents(), points = marks();
    if (!json) {
        paint(screen, system, gpu, sessions, points, found);
        return screen.show(0);
    }
    Json out = Json::object();
    for (const auto &[name, part] : {std::pair("system", &system), std::pair("gpu", &gpu), std::pair("agents", &sessions), std::pair("checkpoints", &points)}) out.set(name, *part);
    Json &all = out.set("attention", Json::array());
    for (const auto &[level, what, fix] : found) {
        Json one = Json::object();
        one.set("level", level);
        one.set("what", what);
        one.set("fix", fix);
        all.push(std::move(one));
    }
    screen.line(dumped(out));
    return screen.show(0);
}

int tell_gpu(Screen &screen, bool json) {
    Asked asked = warden();
    const Json state = card(asked);
    if (json) {
        screen.line(dumped(state));
        return screen.show(0);
    }
    const std::string pad(Screen::pad);
    if (!state["present"].truthy()) {
        screen.line("no NVIDIA card answers. If there is one, nvidia-smi says why.");
        return screen.show(0);
    }
    screen.head(clean(said(state["name"])));
    const double used = amount(state["used"]), total = amount(state["total"]);
    screen.line(pad + "memory " + screen.meter(used / std::max(1.0, total)) + " " + screen.pale(gb(used)) + " of " + gb(total) + " GB");
    screen.line(screen.dim(pad + "busy " + said(state["util"]) + "%   " + said(state["temp"]) + " °C   " + said(state["watts"]) + " of " + said(state["limit"]) + " W"));
    std::vector<Cells> rows;
    bool can = false;
    for (const Json &h : state["holders"].items) {
        const bool free = h["freeable"].truthy();
        can = can || free;
        rows.push_back({must(cut(said(h["label"]), 24)), screen.dim(clean(said(h["kind"]))), screen.pale(gb(amount(h["mib"])) + " GB"), free ? "can be freed" : ""});
    }
    screen.line();
    screen.head("holding it");
    screen.table(rows, pad, 2);
    if (rows.empty()) screen.note("nothing is using it");
    if (state["game"]["running"].truthy()) screen.line(screen.bad("[ **** ]") + " game running: " + screen.pale(clean(said(state["game"]["label"]))));
    if (state["parked"].truthy()) {
        std::vector<std::string> names;
        for (const Json &p : state["parked"].items) names.push_back(clean(said(p)));
        screen.keys({{"entropy gpu restore", "brings back " + joined(names, ", ")}});
    } else if (can) screen.keys({{"entropy gpu free", "asks them to let go"}});
    return screen.show(0);
}

}
