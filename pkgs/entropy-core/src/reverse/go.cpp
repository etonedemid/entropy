// Author: etonedemid
// Going back, and taking that back: go(), apply() and undo() of entropy/reverse.py.
#include "back.hpp"
#include "programs.hpp"
#include "verbs.hpp"

namespace command {
namespace {

constexpr std::size_t shown = 12;

// Where somebody lives, or a folder above that: only Python takes those back, which asks twice. True as well for all that may be one.
bool is_home(const std::string &path, const std::string &of) {
    if (path == of || is_under(of, path) || above(path) == "/home" || path == home() || is_under(home(), path)) return true;
    // Persons can come from elsewhere too. What systemd makes up lies above 60000, unless a record of its own says otherwise.
    const std::string sources = text_of("/etc/nsswitch.conf");
    for (const std::string_view line : lines(sources)) {
        const auto parts = words(line);
        if (parts.empty() || !parts.front().starts_with("passwd")) continue;
        if (parts.front() != "passwd:" || std::ranges::any_of(parts | std::views::drop(1), [](std::string_view w) { return w != "files" && w != "systemd"; })) return true;
    }
    for (const std::string folder : {"/etc/userdb", "/run/userdb", "/run/host/userdb", "/usr/lib/userdb"}) if (!entries(folder).empty()) return true;
    const auto people = read_file("/etc/passwd");
    if (!people || people->contains('\0')) return true;
    for (const std::string_view line : lines(*people)) {
        if (trim(line).empty() || line.starts_with('#')) continue;
        std::vector<std::string_view> fields;
        for (std::string_view rest = line;; ) {
            const std::size_t end = rest.find(':');
            fields.push_back(rest.substr(0, end));
            if (end == rest.npos) break;
            rest.remove_prefix(end + 1);
        }
        const auto uid = fields.size() == 7 ? number<unsigned long>(fields[2]) : std::nullopt;
        if (!uid) return true;
        const auto place = absolute(fields[5], "/");
        if (*uid >= 1000 && *uid < 60000 && (!place || path == *place || is_under(*place, path))) return true;
    }
    return false;
}

// The checkpoint a person most likely means: before the last agent session that could have touched PATH.
Point before_agent(const std::string &path, const std::string &scope) {
    const std::string rel(seen_from(path, must(base(scope))));
    const Point *best = nullptr;
    for (const Point &p : every()) {
        if (p.scope != scope) continue;
        const bool agent = p.kind == "agent" && p.path && !p.path->empty() && (path == *p.path || is_under(path, *p.path));
        if ((!agent && (best || p.kind == "undo")) || !is_there(root_of(p) + "/" + rel)) continue;
        if (agent) return p;
        best = &p;
    }
    if (!best) hand_over();
    return *best;
}

struct Trip {
    std::string path, scope;
    Point to;
    std::string_view name;          // "file", "folder" or "undo"
    bool yes = false, json = false, dry = false, absent = false;
    std::string why = "before going back";
};

class Going {
    const Trip &trip;
    const std::string base_, then;
    Say say;
    std::chrono::steady_clock::time_point told{};

    [[nodiscard]] std::string full(const std::string &rel) const { return full_name(trip.path, rel); }
    [[nodiscard]] std::string place_in(const Point &p) const { return joined_path(root_of(p), seen_from(trip.path, base_)); }

    // At most twenty times a second, and always the end.
    void progress(std::size_t n, std::size_t of) {
        if (!say.shows_progress()) return;
        const auto time = std::chrono::steady_clock::now();
        if (n && time - told < std::chrono::milliseconds(50)) return;
        told = time;
        say.progress(!n && !of ? "" : of ? with_commas(n) + " of " + with_commas(of) : "compared " + with_commas(n));
    }
    Or<Diff> look_now() {
        auto d = compare({.then = then, .now = trip.path, .absent = trip.absent, .seen = [&](std::size_t n) { progress(n, 0); }});
        if (!d) {
            if (d.error().what == Wrong::not_there) return stop("it did not exist at that checkpoint", "pick an older one, or a newer one: entropy reverse list");
            if (d.error().what == Wrong::disappeared) return stop("the checkpoint disappeared while it was being read", "entropy reverse list   shows what is left");
            return stop(std::generic_category().message(d.error().code), "entropy doctor   looks for what is wrong");
        }
        if (!is_folder(root_of(trip.to))) return stop("checkpoint " + trip.to.id + " is gone", "entropy reverse list   shows what is left");
        return *std::move(d);
    }
    [[nodiscard]] std::string names(const std::vector<std::string> &all, std::size_t most = std::string::npos) const {
        return list_of(all, most, [&](const std::string &rel) { return json_text(full(rel)); });
    }
    // The start of the JSON, up to what was done.
    [[nodiscard]] std::string result(const Diff &d, const std::vector<std::string> &kept) const {
        return "{\"path\": " + json_text(trip.path) + ", \"to\": " + json_text(trip.to.id) + ", \"changed\": " + std::to_string(d.changed.size()) + ", \"deleted\": " + std::to_string(d.deleted.size()) +
               ", \"added\": " + std::to_string(d.added.size()) + ", \"kept\": " + list_of(kept, std::string::npos, json_text) + ", \"foreign\": " + std::to_string(d.foreign.size());
    }
    void tell(const Diff &d) {
        say.line(clean(short_name(trip.path)) + " as it was " + when(trip.to.time) + ", " + clean(trip.to.reason) + " (" + trip.to.id + ")");
        std::vector<Changed> listed;
        for (const auto &[rels, sign] : {std::pair(&d.changed, "~"), std::pair(&d.deleted, "+"), std::pair(&d.added, "-")})
            for (const std::string &rel : *rels) listed.push_back({sign, full(rel)});
        if (!listed.empty()) {
            show(say, std::move(listed), trip.path);
            say.line(std::string(Screen::pad) + say.pale(with_commas(d.changed.size())) + " go back   " + say.pale(with_commas(d.deleted.size())) + " come back   " + say.pale(with_commas(d.added.size())) + " get deleted");
        }
        for (const std::string &rel : d.kept | std::views::take(5)) say.note(clean(rel) + " is a subvolume or a mount of its own and stays as it is");
        if (!d.foreign.empty()) say.note(count_of(d.foreign.size(), "name", "names") + " belong to another user and stay; with sudo they go back too");
    }
    void list_errors(const std::vector<std::string> &all, std::string_view hint) {
        for (const std::string &one : all | std::views::take(shown)) say.error_line("  " + one);
        say.error_line(say.dim("  " + std::string(hint) + ", then run the same command again", 2));
    }

    // Marks what there is now, then makes it as it was. Nothing here may leave anything to Python: it would do all of it again.
    int apply(std::optional<Diff> d, const Diff &first) {
        auto saved = make_point({.scope = trip.scope, .reason = trip.why + ": " + short_name(trip.path), .kind = "undo", .path = trip.path});
        if (!saved) return say.complain(saved.error());
        if (!d) {                               // a question may stand for a long time, and work goes on meanwhile
            auto again = look_now();
            if (!again) return say.complain(again.error());
            d = std::move(*again);
        }
        Back job(then, trip.path, place_in(*saved), *d, [&](std::size_t n, std::size_t of) { progress(n, of); });
        Or<> went;
        {
            const Patient patient({SIGINT, SIGTERM}, {SIGHUP});
            went = job.run();
        }
        progress(0, 0);
        if (!went) {
            Stop why = std::move(went.error());
            const bool own = !why.hint.empty();     // it says what to do first
            why.hint = (own ? why.hint : "the same command again finishes it") + "\nall that was there before is in checkpoint " + saved->id + ": entropy reverse undo   " + (own ? "puts it back" : "takes it back");
            return say.complain(why);
        }
        if (trip.json) {
            std::string out = result(first, job.kept) + ", \"done\": true, \"undo\": " + json_text(saved->id) + ", \"failed\": ";
            out += list_of(job.failed, std::string::npos, [&](const Back::Failure &f) { return "{\"path\": " + json_text(full(f.rel)) + ", \"why\": " + json_text(f.why) + "}"; });
            say.line(out + ", \"meanwhile\": " + names(job.meanwhile) + "}");
        } else {
            if (!job.failed.empty()) {
                say.warn(count_of(job.failed.size(), "name", "names") + " could not go back:");
                std::vector<std::string> all;
                for (const auto &[rel, reason] : job.failed | std::views::take(shown)) all.push_back(shortened(rel.empty() ? trip.path : rel, 80) + ": " + reason);
                list_errors(all, "close what uses them, or look at their permissions");
            }
            if (!job.meanwhile.empty()) {
                say.warn(count_of(job.meanwhile.size(), "file", "files") + " changed while this ran and stayed as they are:");
                std::vector<std::string> all;
                for (const std::string &rel : job.meanwhile | std::views::take(shown)) all.push_back(shortened(rel.empty() ? trip.path : rel, 90));
                list_errors(all, "close the program that writes them");
            }
            for (const std::string &rel : job.kept | std::views::drop(d->kept.size()) | std::views::take(5)) say.note(clean(rel) + " stays: it is a subvolume, a mount or another user's");
            say.done("done");
            say.line(say.dim(std::string(Screen::pad) + "entropy reverse undo   takes this back"));
        }
        return say.finish(job.failed.empty() && job.meanwhile.empty() ? 0 : 1, true);
    }
public:
    explicit Going(const Trip &what) : trip(what), base_(must(base(what.scope))), then(place_in(what.to)) {}

    int run() {
        can_ask(say, trip.yes || trip.dry);
        std::optional<Alone> alone;
        if (!trip.dry) {
            auto taken = Alone::take({trip.scope});
            if (!taken) hand_over();
            alone.emplace(std::move(*taken));
        }
        auto d = look_now();
        if (!d) { progress(0, 0); hand_over(); }        // it says why
        if (!trip.json) tell(*d);
        if (trip.dry || !d->size()) {
            if (trip.json) {
                constexpr std::size_t most = 5000;
                say.line(result(*d, d->kept) + ", \"done\": false, \"names\": {\"changed\": " + names(d->changed, most) + ", \"deleted\": " + names(d->deleted, most) + ", \"added\": " + names(d->added, most) + "}}");
            } else if (!d->size()) say.line(d->foreign.empty() ? "nothing to do: it is the same." : "nothing to do: all that is yours is the same.");
            return say.finish(0, false);
        }
        const auto answer = confirmed(say, "go back?", trip.yes);
        if (!answer) return answer.error().code == 130 ? stopped_by_person(say) : say.complain(answer.error());
        if (!*answer) return say.finish(1, true);
        if (!is_folder(root_of(trip.to))) return say.complain(Stop{"checkpoint " + trip.to.id + " is gone", "entropy reverse list   shows what is left"});
        try {
            const Diff first = trip.yes ? *d : std::move(*d);
            return apply(trip.yes ? std::optional(*std::move(d)) : std::nullopt, first);
        } catch (const ToPython &) {
            return say.complain(Stop{"stopped by something this program does not know", "entropy reverse undo   takes back what was done"});
        } catch (const std::exception &e) {
            return say.complain(Stop{std::string("stopped: ") + e.what(), "entropy reverse undo   takes back what was done"});
        }
    }
};

// Is PLACE, in one of the folders that entropy-move-home gave their name, from before that in the checkpoint? Python says where it is then.
bool other_name_then(const std::string &place, const std::string &path) {
    for (const std::string_view in : {"/.config/", "/.cache/", "/.local/share/", "/.local/state/"}) {
        const auto old = [&](const std::string &of) {
            const std::string ours = std::string(in) + "entropy";
            const auto at = (of + "/").find(ours + "/");
            return at == std::string::npos ? std::string() : of.substr(0, at) + std::string(in) + "omarchy";
        };
        const std::string was = old(place), now = old(path);
        if (was.empty() || now.empty()) continue;
        const auto then = look(was).value_or(std::nullopt), today = look(now).value_or(std::nullopt);
        if (then && S_ISDIR(then->st_mode) && today && S_ISLNK(today->st_mode)) return true;
    }
    return false;
}

int go(const Trip &trip) {
    const std::string of = must(base(trip.scope));
    if (trip.to.scope != trip.scope || is_home(trip.path, of)) hand_over();
    if (trip.scope == "system" && ::geteuid() != 0 && !trip.dry) hand_over();       // root from the start, with a password
    if (!is_text(trip.path)) hand_over();           // a list of checkpoints with such a name in it is Python's
    const std::string root = root_of(trip.to), rel(seen_from(trip.path, of));
    if (absolute(root, "/") != root) hand_over();
    // Where a folder above was a link then, reading through it would read today's files.
    const Fd top(open_raw(AT_FDCWD, root, O_PATH | O_DIRECTORY));
    if (!top) hand_over();
    if (rel.contains('/'))
        if (const auto folder = open_inside(top.get(), rel.substr(0, rel.rfind('/')), O_PATH); !folder && folder.error() != ENOENT && folder.error() != ENOTDIR) hand_over();
    if (trip.name != "undo" && other_name_then(joined_path(root, rel), trip.path)) hand_over();
    const auto was = look(joined_path(root, rel));
    if (!was) hand_over();
    if (const auto folder = open_folder(std::string(above(trip.path))); !folder && folder.error() != ENOENT) hand_over();       // through a link there now: an undo
    if (*was && trip.name != "undo" && S_ISDIR((*was)->st_mode) != (trip.name == "folder")) hand_over();
    return Going(trip).run();
}

Trip trip_for(const Options &said, std::string_view name) {
    return {.path = {}, .scope = {}, .to = {}, .name = name, .yes = said.has("yes"), .json = said.has("json"), .dry = said.has("dry-run")};
}

}

int back(const Options &said, const std::vector<std::string> &rest, bool folder) {
    const std::string &name = only(rest);
    if (name.empty()) hand_over();
    std::array<char, PATH_MAX> room{};
    const std::string here = name.starts_with('/') ? "/" : ::getcwd(room.data(), room.size()) ? std::string(room.data()) : "";
    Trip trip = trip_for(said, folder ? "folder" : "file");
    // The place itself may be a link; what leads to it is resolved.
    const std::string whole = must(absolute(name, here));
    if (whole == "/") hand_over();
    trip.path = joined_path(must(resolved(std::string(above(whole)))), last_name(whole));
    if (const auto s = status(std::string(above(trip.path))); !s && errno != ENOENT) hand_over();
    trip.scope = scope_of(trip.path);
    if (trip.scope.empty() || trip.path == must(base(trip.scope))) hand_over();
    const auto to = said.found.find("to");
    trip.to = to != said.found.end() && !to->second.empty() ? named(to->second) : before_agent(trip.path, trip.scope);
    return go(trip);
}

int undo(const Options &said, const std::vector<std::string> &rest) {
    if (!rest.empty() || is_there("/run/entropy/next-system")) hand_over();
    for (const Point &p : every()) {
        if (p.kind != "undo" || (!p.path && p.scope != "system")) continue;
        if (!p.path || absolute(*p.path, "/") != *p.path || scope_of(*p.path) != p.scope) hand_over();
        Trip trip = trip_for(said, "undo");
        trip.path = *p.path;
        trip.scope = p.scope;
        trip.to = p;
        trip.absent = true;
        trip.why = "before undoing";
        return go(trip);
    }
    hand_over();
}

}
