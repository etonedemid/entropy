// Author: etonedemid
// The sessions of pi and omp, which work with many providers. A session can be a copy of another up to a point, and a prompt then
// stands in both: it counts for the reply that was there first. The rules of collectors.py, without ripgrep.
#include "usage.hpp"
#include <algorithm>

using namespace entropy;

namespace usage {
namespace {

enum Kind : std::uint8_t { asked, reply, summary, model_change, spent };
struct Event {
    Kind kind = asked;
    bool codex = false;                                     // it went through Codex' own interface
    bool unsent = false;                                    // an error of ours, before anything was sent
    bool counted = false;                                   // it says what was used, and when
    bool entry = false;                                     // its key can stand in another file too
    std::int64_t line = 0;
    std::uint32_t provider = 0, model = 0;
    Day day = no_day;
    std::uint64_t key = 0;
    Tokens tokens{};
};
struct Session {
    Found file;
    std::uint64_t ends = 0;
    std::int64_t offset = 0, lines = 0;
    bool loose = false;                                     // the last event is of a line without an end: it is read again
    std::string parent;
    std::vector<Event> events;
};

constexpr std::array nothing = std::to_array<Want>({{""}});
constexpr std::array usage_keys = std::to_array<Want>({{"input"}, {"inputTokens"}, {"input_tokens"}, {"output"}, {"outputTokens"}, {"output_tokens"}, {"cacheRead"}, {"cacheReadTokens"}, {"cache_read"}, {"cache_read_input_tokens"},
    {"cacheWrite"}, {"cacheWriteTokens"}, {"cache_write"}, {"cache_creation_input_tokens"}, {"totalTokens"}, {"total_tokens"}});
constexpr std::array message_keys = std::to_array<Want>({{"role"}, {"provider"}, {"model"}, {"api"}, {"usage", usage_keys}, {"attribution"}, {"synthetic"}, {"stopReason"}, {"errorId", nothing}, {"duration", nothing},
    {"errorStatus", nothing}, {"responseId"}, {"timestamp"}});
constexpr std::array entry_keys = std::to_array<Want>({{"type"}, {"id"}, {"timestamp"}, {"provider"}, {"model"}, {"modelId"}, {"api"}, {"usage", usage_keys}, {"message", message_keys}, {"parentSession"}});

bool is(const Json &value, std::string_view text) { return value.is_string() && value.text == text; }
std::string text_or(const Json &value) { return given(value) ? str(value) : std::string(); }
std::int64_t first_of(const Json &usage, std::initializer_list<std::string_view> keys) {
    for (std::string_view key : keys) if (const Json *v = usage.find(key)) return token_count(*v);
    return 0;
}

// Fills in what the line says; nothing when it says nothing that counts.
std::optional<Event> event_of(const Json &all, const std::string &path, std::int64_t line, Names &names) {
    if (!all.is_object()) return std::nullopt;
    Event e;
    e.line = line;
    const Json &message = all["message"], *usage = nullptr, *from = nullptr;
    std::string provider, model;
    if (is(all["type"], "message")) {
        if (is(message["role"], "assistant")) {
            e.kind = reply, from = &message, usage = &message["usage"];
            e.unsent = is(message["stopReason"], "error") && message.find("errorId") && !message.find("duration") && !message.find("errorStatus") && !message.find("responseId");
        } else if (is(message["role"], "toolResult") && message["usage"].is_object()) e.kind = summary, usage = &message["usage"];
        else if (is(message["role"], "user") && !is(message["attribution"], "agent") && !(message["synthetic"].type == Json::Bool && message["synthetic"].flag)) e.kind = asked;
        else return std::nullopt;
    } else if (is(all["type"], "model_change")) {
        e.kind = model_change;
        provider = text_or(all["provider"]), model = text_or(all["modelId"]);
        if (provider.empty() && all["model"].is_string()) {
            const std::string &both = all["model"].text;
            const std::size_t cut = both.find('/');
            provider = both.substr(0, cut), model = cut == std::string::npos ? "" : both.substr(cut + 1);
        }
        if (provider.empty()) return std::nullopt;
    } else if (is(all["type"], "usage")) e.kind = spent, from = &all, usage = &all["usage"];
    else if ((is(all["type"], "compaction") || is(all["type"], "branch_summary")) && all["usage"].is_object()) e.kind = summary, usage = &all["usage"];
    else return std::nullopt;
    if (from) provider = text_or((*from)["provider"]), model = text_or((*from)["model"]), e.codex = text_or((*from)["api"]).starts_with("openai-codex");
    e.provider = names.of(provider), e.model = names.of(model);
    if (e.kind == model_change) return e;

    const Json &when = all["timestamp"].type != Json::Null ? all["timestamp"] : message["timestamp"];
    e.day = local_day(&when);
    const std::string id = text_or(all["id"]);
    if (is(message["role"], "assistant") && message["responseId"].is_string() && !message["responseId"].text.empty() && message["timestamp"].type != Json::Null)
        e.key = name_sum("response\n" + text_or(message["provider"]) + "\n" + message["responseId"].text + "\n" + str(message["timestamp"]));
    else if (!id.empty() && given(when)) e.key = name_sum("entry\n" + id + "\n" + str(when)), e.entry = true;
    else if (!id.empty()) e.key = name_sum("path\n" + path + "\n" + id);
    else e.key = name_sum("line\n" + path + "\n" + std::to_string(line));
    if (usage) {
        e.tokens = {first_of(*usage, {"input", "inputTokens", "input_tokens"}), first_of(*usage, {"output", "outputTokens", "output_tokens"}),
                    first_of(*usage, {"cacheRead", "cacheReadTokens", "cache_read", "cache_read_input_tokens"}), first_of(*usage, {"cacheWrite", "cacheWriteTokens", "cache_write", "cache_creation_input_tokens"})};
        if (e.tokens == Tokens{}) e.tokens[0] = first_of(*usage, {"totalTokens", "total_tokens"});
        e.counted = e.tokens != Tokens{} && e.day != no_day;
    }
    return e;
}

std::string parent_in(const Json &header) {
    const Json &parent = header["parentSession"];
    return parent.is_string() && !parent.text.empty() && !parent.text.contains('\0') ? resolved(expanded(parent.text)) : "";
}

int read_session(Session &s, const Found &now, Names &names) {
    if (s.file.inode && s.file.mtime == now.mtime && s.file.size == now.size) return 0;
    static const Marks marks({"\"usage\"", "\"role\"", "\"model_change\""});
    auto fd = open_file(now.path);
    if (!fd) return fd.error().code ? fd.error().code : EINVAL;
    Session next;
    if (now.size > s.file.size && s.file.device == now.device && s.file.inode == now.inode && s.ends == ends_of(*fd, s.offset)) {
        next = s;
        if (next.loose) next.events.pop_back();
        next.loose = false;
    }
    next.file = now;
    Feed feed(*fd, next.offset);
    for (Line line; feed.next(line);) {
        const bool first = next.offset == 0;
        if (line.whole) next.offset += line.size, ++next.lines;
        std::string_view text = line.text;
        text.remove_prefix(std::min(text.find_first_not_of('\0'), text.size()));     // what a crash left there
        if (!first && !marks.in(text)) continue;
        const auto all = pick(text, entry_keys);
        if (!all) continue;
        if (first) next.parent = parent_in(*all);
        if (auto e = event_of(*all, now.path, next.lines + (line.whole ? 0 : 1), names)) next.events.push_back(*e), next.loose = !line.whole;
    }
    if (feed.error()) return feed.error();
    next.ends = ends_of(*fd, next.offset);
    s = std::move(next);
    return 0;
}

constexpr std::string_view kind = "pi 1";
std::string packed(const std::vector<Session> &files, const Names &names) {
    Out out;
    out.count(names.size());
    for (std::uint32_t i = 0; i < names.size(); ++i) out.text(names[i]);
    out.count(files.size());
    for (const Session &s : files) {
        out.text(s.file.path);
        out.number(s.file.size), out.number(s.file.mtime), out.count(s.file.device), out.count(s.file.inode), out.whole(s.ends), out.number(s.offset), out.number(s.lines);
        out.count(s.loose), out.text(s.parent), out.count(s.events.size());
        std::int64_t line = 0;
        Day day = 0;
        for (const Event &e : s.events) {
            out.count(e.kind | (e.codex ? 8U : 0U) | (e.unsent ? 16U : 0U) | (e.counted ? 32U : 0U) | (e.entry ? 64U : 0U));
            out.number(e.line - line), out.count(e.provider), out.count(e.model), out.number(e.day - day), out.whole(e.key);
            line = e.line, day = e.day;
            if (e.counted) for (std::int64_t n : e.tokens) out.number(n);
        }
    }
    return out.all();
}
bool unpacked(std::string_view bytes, std::vector<Session> &files, Names &names) {
    In in(bytes);
    const std::size_t several = in.several(1);
    for (std::size_t i = 0; i < several; ++i) if (names.of(in.text()) != i) return false;
    files.resize(in.several(24));
    for (Session &s : files) {
        s.file.path = in.text();
        s.file.size = in.number(), s.file.mtime = in.number(), s.file.device = in.count(), s.file.inode = in.count(), s.ends = in.whole(), s.offset = in.number(), s.lines = in.number();
        s.loose = in.count(), s.parent = in.text();
        s.events.resize(in.several(13));
        if (s.loose && s.events.empty()) return false;
        std::int64_t line = 0;
        Day day = 0;
        for (Event &e : s.events) {
            const std::uint64_t how = in.count();
            if ((how & 7U) > spent) return false;
            e.kind = static_cast<Kind>(how & 7U), e.codex = how & 8U, e.unsent = how & 16U, e.counted = how & 32U, e.entry = how & 64U;
            e.line = line = stepped(line, in.number());
            const std::uint64_t provider = in.count(), model = in.count();
            if (provider >= names.size() || model >= names.size()) return false;
            e.provider = static_cast<std::uint32_t>(provider), e.model = static_cast<std::uint32_t>(model);
            e.day = day = static_cast<Day>(stepped(day, in.number()));
            e.key = in.whole();
            if (e.counted) for (auto &n : e.tokens) n = in.number();
        }
        if (!in.good()) return false;
    }
    return in.done();
}

}

struct Sessions {
    Names names;
    std::vector<Session> files;                             // by path
    std::map<std::string, std::size_t> places;
    std::vector<std::size_t> root;                          // of each file
};

bool session_holds(const std::string &path, std::string_view more);
bool session_holds(const std::string &path, std::string_view more) {
    Sessions all, whole, back;
    Session grown, once;
    (void)read_session(grown, look_at(path), all.names);
    if (!write_all(Fd(open_raw(AT_FDCWD, path, O_WRONLY | O_APPEND)), more, path)) return true;
    if (read_session(grown, look_at(path), all.names) || read_session(once, look_at(path), whole.names)) return true;
    all.files.push_back(std::move(grown)), whole.files.push_back(std::move(once));
    const std::string bytes = packed(all.files, all.names);
    return bytes == packed(whole.files, whole.names) && unpacked(bytes, back.files, back.names) && packed(back.files, back.names) == bytes;
}
bool sessions_from(std::string_view bytes);
bool sessions_from(std::string_view bytes) {
    Sessions all;
    return unpacked(bytes, all.files, all.names);
}

PiStore::PiStore(bool from_scratch) : zone_(zone()), again(from_scratch) {
    for (auto &root : pi_roots()) if (is_folder(root)) roots.push_back(std::move(root));
    for (std::size_t i = 0; i < roots.size(); ++i)
        for (auto &path : files_under(roots[i], [](const Entry &e) { return e.type == DT_REG && e.name.ends_with(".jsonl"); }, &whole)) files.emplace_back(i, look_at(std::move(path)));
    std::ranges::sort(files, {}, [](const auto &f) -> const std::string & { return f.second.path; });
}
PiStore::~PiStore() = default;

std::uint64_t PiStore::sum() {
    std::vector<Found> all;
    all.reserve(files.size());
    for (const auto &[root, file] : files) all.push_back(file);
    return quick(zone_, sum_of(all));
}

void PiStore::load() {
    if (read) return;
    read = std::make_unique<Sessions>();
    if (files.empty()) return;
    const std::string cache = own_cache(), path = cache.empty() ? "" : under(cache, "pi");
    std::unordered_map<std::string, Session> kept;
    if (!path.empty() && !again)
        if (const auto bytes = kept_in(path, kind, zone_)) {
            std::vector<Session> had;
            if (unpacked(*bytes, had, read->names)) for (auto &s : had) { std::string name = s.file.path; kept.emplace(std::move(name), std::move(s)); }
            else read->names = {};
        }
    bool changed = kept.size() != files.size();
    for (const auto &[root, file] : files) {
        Session s;
        if (const auto had = kept.find(file.path); had != kept.end()) s = std::move(had->second);
        changed = changed || s.file.size != file.size || s.file.mtime != file.mtime;
        if (read_session(s, file, read->names)) { whole = false; if (!s.file.inode) continue; }
        read->places.emplace(file.path, read->files.size());
        read->files.push_back(std::move(s));
        read->root.push_back(root);
    }
    if (changed && !path.empty())
        if (auto done = keep_in(path, kind, zone_, packed(read->files, read->names)); !done) warn("pi", "could not write the index: " + done.error().text);
}

std::set<std::string> PiStore::providers() {
    load();
    std::set<std::string> out;
    std::set<std::pair<std::uint32_t, std::uint32_t>> seen;
    for (const Session &s : read->files)
        for (const Event &e : s.events)
            if ((e.kind == reply || e.kind == model_change || e.kind == spent) && seen.emplace(e.provider, e.model).second) out.insert(read->names[e.provider] + "\n" + read->names[e.model]);
    return out;
}

void PiStore::rows(const Accept &accept, const Take &take, Day scan_day) {
    load();
    if (read->files.empty()) return;
    const auto &names = read->names;
    std::map<std::tuple<std::uint32_t, std::uint32_t, bool>, bool> known;
    struct Target { std::uint32_t provider = 0, model = 0; bool codex = false; };
    const auto takes = [&](const Target &t) {
        const auto [at, fresh] = known.try_emplace({t.provider, t.model, t.codex}, false);
        if (fresh) at->second = accept(names[t.provider], names[t.model], t.codex);
        return at->second;
    };

    // The sessions a session was copied from, one after the other. They need not lie under a root.
    std::unordered_map<std::string, std::string> elsewhere;
    const auto parent_of = [&](const std::string &path) -> std::string {
        if (const auto at = read->places.find(path); at != read->places.end()) return read->files[at->second].parent;
        const auto [at, fresh] = elsewhere.try_emplace(path);
        if (!fresh) return at->second;
        if (const auto fd = open_file(path)) {
            Feed feed(*fd, 0);
            if (Line line; feed.next(line)) if (const auto header = pick(line.text, entry_keys)) at->second = parent_in(*header);
        }
        return at->second;
    };
    const auto ancestors = [&](const std::string &path) {
        std::set<std::string> found;
        for (std::string parent = parent_of(path); !parent.empty() && !found.contains(parent) && parent != path && found.size() < 10'000; parent = parent_of(parent)) found.insert(parent);
        return found;
    };

    using Whose = std::tuple<std::uint64_t, std::uint32_t, std::uint32_t>;         // a key, its provider and model
    struct Booking { bool unanswered; std::size_t depth, file; std::int64_t line; Whose whose; };
    std::unordered_map<std::uint64_t, Booking> owner;                               // of each prompt: the first of all that have it
    struct Counted { std::size_t root, file; std::int64_t line; std::uint64_t key; Target target; Day day; Tokens tokens; std::int64_t prompts; std::vector<std::uint64_t> asks; };
    std::vector<Counted> found;
    bool shared_ids = false;

    const auto fold = [&](std::size_t file, bool ours) {
        const Session &s = read->files[file];
        const std::size_t depth = ancestors(s.file.path).size();
        const bool typed = std::ranges::any_of(s.events, [](const Event &e) { return e.kind == asked; });
        struct Ask { const Event *event; std::optional<Target> before; };
        enum { none, unsent, sent } failure = none;
        Target failed;
        std::optional<Target> context;
        std::vector<Ask> open;
        const auto give = [&](std::int64_t line, std::uint64_t key, bool unanswered, const Target &t, Day day, const Tokens &tokens, std::int64_t prompts, std::vector<const Event *> asks, bool taken) {
            Counted c{read->root[file], file, line, key, t, day, tokens, prompts, {}};
            for (const Event *ask : asks) {
                const Booking here{unanswered, depth, file, line, {key, t.provider, t.model}};
                const auto [at, fresh] = owner.try_emplace(ask->key, here);
                // Files are numbered by their paths.
                if (!fresh && std::tuple(unanswered, depth, file, line) < std::tuple(at->second.unanswered, at->second.depth, at->second.file, at->second.line)) at->second = here;
                c.asks.push_back(ask->key);
                shared_ids = shared_ids || (taken && ours && ask->entry);
            }
            if (taken && ours) found.push_back(std::move(c));
        };
        const auto unanswered = [&] {
            for (const Ask &ask : open) {
                const std::optional<Target> target = failure == none ? ask.before : failure == sent ? std::optional(failed) : std::nullopt;
                if (ask.event->day == no_day || !target) continue;
                give(ask.event->line, quick("asked", ask.event->key), true, *target, ask.event->day, {}, 1, {ask.event}, takes(*target));
            }
        };
        for (const Event &e : s.events) {
            const Target own{e.provider, e.model, e.codex};
            if (e.kind == model_change) { context = own; continue; }
            if (e.kind == asked) {
                if (!open.empty()) {
                    unanswered();
                    if (failure != none) open.clear();
                    else std::erase_if(open, [](const Ask &ask) { return ask.before.has_value(); });
                    failure = none;
                }
                open.push_back({&e, context});
                continue;
            }
            Target target = own;
            if (e.kind == summary) { if (!context) continue; target = *context; }
            else if (e.kind == reply) context = own;
            std::vector<Ask> answered;
            if (e.kind == reply) {
                if (e.counted) answered = std::move(open), open.clear(), failure = none;
                else if (!open.empty() && failure == none) failure = e.unsent ? unsent : sent, failed = own;
            }
            if (!e.counted) continue;
            const bool taken = takes(target);
            std::map<Day, std::vector<const Event *>> days;
            const auto real = [&](Day d) { return d == on_scan ? scan_day : d; };
            for (const Ask &ask : answered) if (ask.event->day != no_day) days[real(ask.event->day)].push_back(ask.event);
            std::vector<const Event *> asks;
            if (const auto same = days.find(real(e.day)); same != days.end()) asks = std::move(same->second), days.erase(same);
            const auto n = static_cast<std::int64_t>(asks.size());
            give(e.line, e.key, false, target, e.day, e.tokens, (e.kind == reply && !typed ? 1 : 0) + n, std::move(asks), taken);
            for (auto &[day, more] : days) {
                const auto count = static_cast<std::int64_t>(more.size());
                give(e.line, quick("prompt " + std::to_string(day), e.key), false, target, day, {}, count, std::move(more), taken);
            }
        }
        unanswered();
    };

    std::set<std::size_t> done;
    for (std::size_t i = 0; i < read->files.size(); ++i)
        if (std::ranges::any_of(read->files[i].events, [&](const Event &e) { return (e.kind == reply || e.kind == spent || e.kind == model_change) && takes({e.provider, e.model, e.codex}); })) fold(i, true), done.insert(i);
    if (shared_ids) {
        // Relatives of these that belong to somebody else can have a prompt first.
        std::unordered_map<std::string, List> children;
        for (const Session &s : read->files) if (!s.parent.empty()) children[s.parent].push_back(s.file.path);
        std::set<std::string> family;
        List queue;
        for (std::size_t i : done) queue.push_back(read->files[i].file.path);
        while (!queue.empty()) {
            const std::string path = std::move(queue.back());
            queue.pop_back();
            if (!family.insert(path).second) continue;
            for (const auto &a : ancestors(path)) queue.push_back(a);
            if (const auto at = children.find(path); at != children.end()) queue.insert(queue.end(), at->second.begin(), at->second.end());
        }
        for (const auto &path : family)
            if (const auto at = read->places.find(path); at != read->places.end() && !done.contains(at->second)) fold(at->second, false);
    }

    std::ranges::stable_sort(found, {}, [](const Counted &c) { return std::tuple(c.root, c.file, c.line); });
    std::unordered_map<std::uint64_t, std::size_t> first;
    std::vector<Counted *> rows;
    std::vector<std::vector<std::size_t>> holders;
    for (Counted &c : found) {
        const auto [at, fresh] = first.try_emplace(c.key, rows.size());
        if (fresh) {
            const Whose whose{c.key, c.target.provider, c.target.model};
            c.prompts -= std::ranges::count_if(c.asks, [&](std::uint64_t ask) { return owner.at(ask).whose != whose; });
            rows.push_back(&c);
            holders.emplace_back();
        }
        if (auto &held = holders[at->second]; !std::ranges::contains(held, c.file)) held.push_back(c.file);
    }
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Counted &c = *rows[i];
        if (c.prompts == 0 && c.tokens == Tokens{}) continue;
        std::size_t file = c.file;
        if (const auto &held = holders[i]; held.size() > 1) {
            std::vector<std::size_t> originals;
            for (std::size_t f : held) {
                const auto older = ancestors(read->files[f].file.path);
                if (std::ranges::none_of(held, [&](std::size_t other) { return older.contains(read->files[other].file.path); })) originals.push_back(f);
            }
            file = std::ranges::min(originals.empty() ? held : originals);
        }
        take({c.day == on_scan ? scan_day : c.day, name_sum(read->files[file].file.path), names[c.target.model], c.tokens, c.prompts});
    }
}

}
