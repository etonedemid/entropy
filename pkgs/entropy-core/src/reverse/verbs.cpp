// Author: etonedemid
#include "verbs.hpp"
#include "held.hpp"
#include "places.hpp"
#include "programs.hpp"
#include "../command/commands.hpp"
#include <entropy/lock.hpp>

namespace command {

const std::string &only(const std::vector<std::string> &rest) {
    if (rest.size() != 1) hand_over();
    return rest.front();
}

Point named(const std::string &name) {
    const Point *found = nullptr;
    for (const Point &p : every()) {
        if (name != p.id && name != std::to_string(p.number)) continue;
        if (found) hand_over();
        found = &p;
    }
    if (!found) hand_over();
    return *found;
}

// -- questions
void can_ask(const Say &say, bool yes) {
    if (!yes && say.terminal() && program(tool("gum")).empty()) hand_over();
}
Or<bool> confirmed(Say &say, const std::string &question, bool yes) {
    if (yes) return true;
    if (!say.terminal()) return stop("this needs an answer and there is no terminal to ask in", "add --yes if you are sure", 2);
    if (!say.flush()) return stop("", {}, 130);
    const int code = on_terminal({"gum", "confirm", "--show-help=false", "--default=false", "--affirmative=yes", "--negative=no", "--padding=0 0 0 8", "--prompt.foreground=7",
                                  "--selected.background=7", "--selected.foreground=0", "--unselected.background=0", "--unselected.foreground=9", question});
    if (code > 1) return stop("", {}, 130);
    return code == 0;
}
int stopped_by_person(Say &say) {
    say.error_line("\nstopped.");
    return 130;
}

// -- marking
namespace {

// The top of the git checkout PATH is in, else PATH.
std::string project(const std::string &path) {
    for (std::string p = path; p != "/" && !p.empty(); p = std::string(above(p)))
        if (exists(joined_path(p, ".git"))) return p != home() ? p : path;
    return path;
}

// Two sessions that start together take turns, for a few seconds at most.
std::optional<Lock> taking_turns() {
    std::string folder = ::geteuid() == 0 ? "/run" : variable("XDG_RUNTIME_DIR").value_or("");
    if (folder.empty()) folder = "/run/user/" + std::to_string(::getuid());
    if (!is_folder(folder)) {                           // no login session, such as a plain ssh command or a timer
        folder = home() + "/.cache";
        (void)make_folders(folder);
    }
    auto lock = Lock::take(folder + "/entropy-mark.lock", Deadline(std::chrono::seconds(5)));
    return lock ? std::optional(std::move(*lock)) : std::nullopt;
}

std::string here() {
    std::array<char, PATH_MAX> room{};
    return ::getcwd(room.data(), room.size()) ? std::string(room.data()) : std::string();
}

}

int mark(const Options &said, const std::vector<std::string> &rest) {
    if (said.has("hook")) hand_over();                  // silent whatever happens, with a log of its own
    auto of = [&](const char *name) {
        const auto it = said.found.find(name);
        return it == said.found.end() ? std::string() : it->second;
    };
    const std::string agent = of("agent"), kind = said.has("kind") ? of("kind") : agent.empty() ? "manual" : "agent";
    if (!std::ranges::contains(std::array<std::string_view, 5>{"agent", "update", "manual", "undo", "timeline"}, kind)) hand_over();
    rehearse();
    Wish wish{.scope = said.has("system") ? "system" : "home", .reason = {}, .kind = kind};
    std::optional<Lock> turn;
    bool fresh = false;
    if (!agent.empty()) {
        const std::string path = project(must(resolved(must(absolute(said.has("path") ? of("path") : ".", here())))));
        wish = {.scope = scope_of(path), .reason = {}, .kind = "agent", .path = path};
        if (wish.scope.empty() || !is_text(path)) hand_over();
        turn = taking_turns();
        for (const Point &p : read_points()) {
            if (p.scope != wish.scope) continue;
            if (static_cast<double>(p.time) < now() - 600) break;
            if (p.kind == "agent" && p.path == path) { fresh = true; break; }
        }
        wish.reason = agent + " started in " + (path == home() ? "your home" : path == "/" ? "/" : std::string(last_name(path)));
    } else {
        if (!of("path").empty()) wish.path = must(absolute(of("path"), here()));
        if (wish.path && !is_text(*wish.path)) hand_over();
        wish.pinned = said.has("pin");
        wish.reason = joined(rest, " ");
        if (wish.reason.empty()) wish.reason = "marked by hand";
    }
    if (!fresh && base(wish.scope).value_or("").empty()) hand_over();
    Say say;
    if (fresh) {
        say.line(said.has("json") ? "null" : std::string(Screen::pad) + "there is one from the last 10 minutes already");
        return say.finish(0, true);
    }
    const auto made = make_point(wish);
    if (!made) return say.complain(made.error());
    turn.reset();
    if (agent.empty()) tidy_up(say);
    if (!said.has("json")) say.done("checkpoint " + made->id + ": " + clean(made->reason));
    else {
        const std::string path = made->path ? json_text(*made->path) : "null";
        say.line("{\"id\": " + json_text(made->id) + ", \"scope\": " + json_text(made->scope) + ", \"time\": " + std::to_string(made->time) + ", \"kind\": " + json_text(made->kind) + ", \"reason\": " +
                 json_text(made->reason) + ", \"path\": " + path + ", \"pinned\": " + (made->pinned ? "true" : "false") + "}");
    }
    return say.finish(0, true);
}

// -- keeping and deleting
int pin(const std::vector<std::string> &rest, bool on) {
    const Point p = named(only(rest));
    Say say;
    const Heard heard = ask({"snapper", "-c", std::string(config_of(p.scope)), "modify", "--userdata", std::string("entropy_pinned=") + (on ? "yes" : ""), std::to_string(p.number)}, std::chrono::seconds(120));
    if (heard.code == 127) return say.complain(Stop{heard.err, "sudo pacman -S snapper"});
    if (heard.code) {
        const std::string words = !trim(heard.err).empty() ? last_line(heard.err) : !trim(heard.out).empty() ? last_line(heard.out) : "exit status " + std::to_string(heard.code);
        return say.complain(Stop{(heard.unheard ? "" : "snapper: ") + words});
    }
    say.line(p.id + (on ? " stays until you unpin it." : " ages like the others now."));
    return say.finish(0, true);
}

int forget(const Options &said, const std::vector<std::string> &rest) {
    const Point p = named(only(rest));
    Say say;
    can_ask(say, said.has("yes"));
    const auto answer = confirmed(say, "delete checkpoint " + p.id + ", " + clean(p.reason) + "? It cannot come back.", said.has("yes"));
    if (!answer) return answer.error().code == 130 ? stopped_by_person(say) : say.complain(answer.error());
    if (!*answer) return 1;
    const auto alone = Alone::take({p.scope});
    if (!alone) return say.complain(alone.error());
    if (const auto gone = delete_point(p); !gone) return say.complain(gone.error());
    say.line(p.id + " is gone.");
    return say.finish(0, true);
}

int prune(const Options &said, const std::vector<std::string> &) {
    const bool dry = said.has("dry-run"), json = said.has("json");
    const bool root = ::geteuid() == 0 && !dry;
    rehearse();
    Say say;
    try {
        std::optional<Measuring> space;
        if (root && !base("home").value_or("").empty()) space.emplace();
        const auto gone = prune_points(dry, [&](const Point &p, const std::string &why) {
            if (!json) say.line(p.id + "  " + when(p.time) + "  " + shortened(p.reason, 60) + "  " + say.dim(why));
        }, space ? &*space : nullptr, &say);
        if (!gone) return say.complain(gone.error());
        if (const int code = root ? tidy_system(say) : 0) return say.finish(code < 126 ? code : 1, true);
        const long held = space ? space->total(read_points()) : used(read_points());
        if (json) {
            const double gib = number<double>(with_digits(static_cast<double>(held) / (1U << 30U), 2)).value_or(0);
            say.line("{\"deleted\": " + list_of(*gone, std::string::npos, [](const Point &p) { return json_text(p.id); }) + ", \"used_gib\": " + shortest(gib) + "}");
            return say.finish(0, !dry);
        }
        if (const long over = held - (limits().home_gib << 30); over > 0 && !dry)
            say.warn("pinned checkpoints and the last agent sessions still hold " + size_of(static_cast<double>(over)) + " more than the limit; unpin or forget one to free it.");
        if (gone->empty()) say.line("nothing to delete.");
        return say.finish(0, !dry);
    } catch (const ToPython &) {
        if (say.said_any() || !dry) return say.complain(Stop{"a checkpoint changed while this ran", "run it again"});
        throw;
    }
}

int tell_reverse(const Options &said) {
    if (said.rest.empty()) hand_over();
    const std::string &name = said.rest.front();
    const std::vector<std::string> rest(said.rest.begin() + 1, said.rest.end());
    if (name == "mark") return mark(said, rest);
    if (name == "changes") return changes(said, rest);
    if (name == "folder" || name == "file") return back(said, rest, name == "folder");
    if (name == "undo") return undo(said, rest);
    if (name == "pin" || name == "unpin") return pin(rest, name == "pin");
    if (name == "forget") return forget(said, rest);
    if (name == "prune") return prune(said, rest);
    hand_over();
}

}
