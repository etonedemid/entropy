// Author: etonedemid
// What changed since a checkpoint: inside a folder by comparing, in the whole home by asking snapper, which reads btrfs's own list of
// differences and is quick however large it is.
#include "listed.hpp"
#include "programs.hpp"
#include "verbs.hpp"

namespace command {
namespace {

using Kinds = std::array<std::pair<std::string_view, const std::vector<std::string> *>, 3>;

Or<Differences> everywhere(const Point &p) {
    const std::string ready = p.scope == "home" ? variable("ENTROPY_NOW").value_or("") : "";
    std::string now = ready;
    struct Moment {             // the checkpoint of this moment goes with the comparison, also when that is stopped
        std::optional<Point> point;
        ~Moment() { if (point) go_on(), (void)delete_point(*point); }
    } moment;
    if (ready.empty() || !std::ranges::all_of(ready, is_digit)) {
        auto made = make_point({.scope = p.scope, .reason = "For a comparison", .kind = "temp"});
        if (!made) return std::unexpected(std::move(made.error()));
        now = std::to_string(made->number);
        moment.point = std::move(*made);
    }
    const std::string hint = "give a folder to look in a smaller place: entropy reverse changes ID FOLDER";
    const Heard heard = ask({"snapper", "-c", std::string(config_of(p.scope)), "status", std::to_string(p.number) + ".." + now}, std::chrono::seconds(120), 1UZ << 31U);
    if (is_stopped()) return stop("", {}, 130);
    if (auto of = std::exchange(moment.point, std::nullopt)) if (auto gone = delete_point(*of); !gone) return std::unexpected(std::move(gone.error()));
    if (heard.unheard) return stop(heard.err, hint);
    if (heard.code) {
        const std::string words = !trim(heard.err).empty() ? last_line(heard.err) : !trim(heard.out).empty() ? last_line(heard.out) : "exit status " + std::to_string(heard.code);
        return stop("snapper: " + words, hint);
    }
    return listed(heard.out);
}

Differences inside(const Point &p, const std::string &path) {
    const std::string then = joined_path(root_of(p), path == must(base(p.scope)) ? "" : seen_from(path, must(base(p.scope))));
    auto d = compare({.then = then, .now = path, .time = std::chrono::seconds(20)});
    if (!d) hand_over();
    Differences out;
    for (auto [from, to] : {std::pair(&d->changed, &out.changed), std::pair(&d->deleted, &out.deleted), std::pair(&d->added, &out.added)})
        for (const std::string &rel : *from) to->push_back(full_name(path, rel));
    out.complete = d->complete;
    return out;
}

std::string summary(const Kinds &kinds) {
    std::string out;
    for (const auto &[name, paths] : kinds) if (!paths->empty()) ((out += out.empty() ? "" : ", ") += with_commas(paths->size()) + " ") += name;
    return out.empty() ? "nothing" : out;
}

}

std::string full_name(const std::string &path, const std::string &rel) { return joined_path(path, rel); }

void show(Say &say, std::vector<Changed> names, const std::string &near, std::size_t most) {
    std::ranges::stable_sort(names, [](const Changed &a, const Changed &b) { return comes_before(a.path, b.path); });
    const Changed *last = nullptr;
    std::size_t shown = 0;
    for (const Changed &one : names) {
        if (last && last->sign == one.sign && one.path.size() > last->path.size() && one.path[last->path.size()] == '/' && one.path.starts_with(last->path)) continue;
        last = &one;
        if (shown++ >= most) continue;
        const std::string name = !near.empty() && one.path != near ? std::string(seen_from(one.path, near)) : short_name(one.path);
        say.line(std::string(Screen::pad) + one.sign + " " + shortened(name, 100));
    }
    if (!shown) say.line();
    if (shown > most) say.note("and " + with_commas(shown - most) + " more");
}

int changes(const Options &said, const std::vector<std::string> &rest) {
    if (rest.empty() || rest.size() > 2) hand_over();
    const Point p = named(rest[0]);
    std::array<char, PATH_MAX> room{};
    std::optional<std::string> path;
    if (rest.size() == 2) {
        const std::string here = rest[1].starts_with('/') ? "/" : ::getcwd(room.data(), room.size()) ? std::string(room.data()) : "";
        path = must(absolute(rest[1], here));
        if (scope_of(*path) != p.scope) hand_over();
    }
    Say say;
    Differences d;
    if (path) d = inside(p, *path);
    else {
        const Patient patient({SIGINT});
        auto all = everywhere(p);
        if (!all && all.error().code == 130) return stopped_by_person(say);
        if (!all) return say.complain(all.error());
        d = std::move(*all);
    }
    const Kinds kinds{{{"changed", &d.changed}, {"deleted", &d.deleted}, {"added", &d.added}}};
    const bool any = std::ranges::any_of(kinds, [](const auto &k) { return !k.second->empty(); });
    if (said.has("json")) {
        constexpr std::size_t most = 5000;
        std::string out = "{\"id\": " + json_text(p.id) + ", \"path\": " + (path ? json_text(*path) : "null") + ", \"counts\": {", names;
        bool more = false;
        for (const auto &[name, paths] : kinds) {
            out += (name == "changed" ? "" : ", ") + json_text(name) + ": " + std::to_string(paths->size());
            names += json_text(name) + ": " + list_of(*paths, most, [](const std::string &x) { return json_text(x); }) + ", ";
            more = more || paths->size() > most;
        }
        say.line(out + "}, " + names + "\"complete\": " + (d.complete ? "true" : "false") + ", \"truncated\": " + (more ? "true" : "false") + "}");
        return say.finish(0, false);
    }
    if (!any) {
        say.line("nothing changed" + (path ? " in " + clean(short_name(*path)) : "") + " since " + when(p.time) + ".");
        return say.finish(0, false);
    }
    say.line("since " + when(p.time) + ", " + clean(p.reason) + ": " + summary(kinds));
    if (!d.complete) say.note("this is what 20 seconds found; there may be more.");
    // The project first, file by file; the rest by folder, because programs write all over a home.
    const std::string near = path ? *path : p.path.value_or("");
    std::vector<Changed> project;
    std::vector<std::pair<std::string, std::size_t>> others;
    std::map<std::string, std::size_t, std::less<>> place;
    for (const auto &[name, paths] : kinds) {
        const std::string sign = name == "changed" ? "~" : name == "deleted" ? "-" : "+";
        for (const std::string &one : *paths) {
            if (!near.empty() && (one == near || is_under(one, near))) { project.push_back({sign, one}); continue; }
            std::string top = short_name(one);
            for (std::size_t at = 0, n = 0; (at = top.find('/', at)) != top.npos; ++at) if (++n == 3) { top.resize(at); break; }
            auto [it, fresh] = place.try_emplace(top, others.size());
            if (fresh) others.emplace_back(top, 1);
            else ++others[it->second].second;
        }
    }
    const bool some = !project.empty();
    show(say, std::move(project), near);
    if (!others.empty()) {
        if (some) say.line(say.dim("\nElsewhere"));
        else say.part(say.dim(""));
        // The person's folders before the programs' own.
        std::ranges::stable_sort(others, [](const auto &a, const auto &b) { return std::pair(a.first.starts_with("~/."), -static_cast<long>(a.second)) < std::pair(b.first.starts_with("~/."), -static_cast<long>(b.second)); });
        constexpr std::size_t most = 12;
        std::vector<std::pair<std::string, std::string>> rows;
        for (const auto &[top, n] : others | std::views::take(most)) rows.emplace_back(with_commas(n), shortened(top, 90));
        say.table(rows, "  ");
        if (others.size() > most) say.note("and " + count_of(others.size() - most, "more folder", "more folders"));
    }
    return say.finish(0, false);
}

}
