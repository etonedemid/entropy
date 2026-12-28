// Author: etonedemid
// Claude Code's transcripts: one line of JSON for each message, in ~/.claude/projects. What counts of a file is kept, and only the
// lines that were added since are read. The rules are those of collectors.py.
#include "usage.hpp"
#include <algorithm>

using namespace entropy;

namespace usage {
namespace {

struct Reply {
    std::uint64_t key = 0, id = 0, session = 0;
    std::uint32_t model = 0;
    Day day = no_day;                                       // no_day here: the line had no time
    Tokens tokens{};
    bool side = false;
    std::int64_t at = no_moment;
};
inline constexpr std::uint32_t unanswered = UINT32_MAX;
struct Prompt {
    std::uint64_t key = 0, session = 0;
    Day day = no_day;
    std::uint32_t model = unanswered;
};
struct Cost {                                               // what a session says it used all in all
    std::uint64_t start = 0, session = 0;
    Day day = no_day;
    std::int64_t at = no_moment;
    std::vector<std::pair<std::uint32_t, Tokens>> models;
};
struct Transcript {
    Found file;
    std::uint64_t ends = 0;
    std::int64_t offset = 0, lines = 0;
    std::vector<Reply> replies;
    std::vector<Prompt> prompts;
    std::vector<Cost> costs;
    std::optional<std::string> stamp;                       // the time that the last count of a session was given
    std::string stamped;                                    // from "timestamp": on, of the last line since that has it
};

// ---- a line -----------------------------------------------------------------------------------------------------------------------
constexpr std::array token_keys = std::to_array<Want>({{"input_tokens"}, {"inputTokens"}, {"output_tokens"}, {"outputTokens"}, {"cache_read_input_tokens"}, {"cacheReadInputTokens"},
    {"cache_creation_input_tokens"}, {"cacheCreationInputTokens"}});
constexpr std::array iteration_keys = std::to_array<Want>({{"type"}, {"model"}, {"input_tokens"}, {"inputTokens"}, {"output_tokens"}, {"outputTokens"}, {"cache_read_input_tokens"},
    {"cacheReadInputTokens"}, {"cache_creation_input_tokens"}, {"cacheCreationInputTokens"}});
constexpr std::array usage_keys = std::to_array<Want>({{"iterations", iteration_keys}, {"input_tokens"}, {"inputTokens"}, {"output_tokens"}, {"outputTokens"}, {"cache_read_input_tokens"},
    {"cacheReadInputTokens"}, {"cache_creation_input_tokens"}, {"cacheCreationInputTokens"}});
constexpr std::size_t enough = 1024;                        // of a text whose beginning says what it is
constexpr std::array block_keys = std::to_array<Want>({{"type"}, {"text", {}, enough}});
constexpr std::array message_keys = std::to_array<Want>({{"role"}, {"id"}, {"model"}, {"timestamp"}, {"usage", usage_keys}, {"content", block_keys, enough}});
constexpr std::array origin_keys = std::to_array<Want>({{"kind"}});
constexpr std::array attachment_keys = std::to_array<Want>({{"type"}, {"commandMode"}, {"isMeta"}, {"origin", origin_keys}});
constexpr std::array any_model = std::to_array<Want>({{"*", token_keys}});
constexpr std::array line_keys = std::to_array<Want>({{"type"}, {"timestamp"}, {"message", message_keys}, {"usage", usage_keys}, {"modelUsage", any_model}, {"startTime"}, {"sessionId"}, {"isMeta", block_keys, enough},
    {"isSidechain", block_keys, enough}, {"isCompactSummary", block_keys, enough}, {"attachment", attachment_keys}, {"promptSource"}, {"content", block_keys, enough}, {"parentUuid"}, {"uuid"}, {"messageId"},
    {"requestId"}, {"model"}});

bool is(const Json &value, std::string_view text) { return value.is_string() && value.text == text; }
bool machine_source(const Json &value) { return is(value, "system") || is(value, "task-notification") || is(value, "peer"); }
std::string first_text(const Json &a, const Json &b, std::string_view otherwise = {}) { return given(a) ? str(a) : given(b) ? str(b) : std::string(otherwise); }

std::optional<std::string> user_text(const Json &line) {
    const Json &content = line["message"]["content"];
    if (content.is_string()) return content.text;
    if (content.type != Json::Array) return std::nullopt;
    std::optional<std::string> text;
    bool any = false;
    for (const Json &block : content.items) {
        if (!block.is_object()) continue;
        any = true;
        if (is(block["type"], "tool_result")) return std::nullopt;
        if (!text && is(block["type"], "text")) text = given(block["text"]) ? str(block["text"]) : std::string();
    }
    if (!any) return std::nullopt;
    return text.value_or(std::string());
}
bool typed_prompt(const Json &line) {
    if (given(line["isMeta"]) || given(line["isSidechain"]) || given(line["isCompactSummary"])) return false;
    if (is(line["type"], "attachment")) {
        const Json &queued = line["attachment"];
        return queued.is_object() && is(queued["type"], "queued_command") && is(queued["commandMode"], "prompt") && !given(queued["isMeta"]) && !machine_source(queued["origin"]["kind"]);
    }
    if (!is(line["type"], "user") || machine_source(line["promptSource"])) return false;
    const auto text = user_text(line);
    if (!text) return false;
    const std::string_view start = strip_left(*text);
    return std::ranges::none_of(std::to_array<std::string_view>({"<task-notification>", "<local-command-stdout>", "<local-command-stderr>", "<local-command-caveat>", "[Request interrupted"}),
                                [&](std::string_view mark) { return start.starts_with(mark); });
}
// Of a line that is a command's own output: the line that was the command. That one was no prompt then.
std::optional<std::string> local_command(const Json &line) {
    std::optional<std::string> text;
    if (is(line["type"], "system")) { if (line["content"].is_string()) text = line["content"].text; }
    else if (is(line["type"], "user")) text = user_text(line);
    if (!text || !line["parentUuid"].is_string()) return std::nullopt;
    const std::string_view start = strip_left(*text);
    if (!start.starts_with("<local-command-stdout>") && !start.starts_with("<local-command-stderr>")) return std::nullopt;
    return line["parentUuid"].text;
}
const Json *time_in(const Json &line, const Json &message) {
    const Json &own = line["timestamp"];
    return own.type != Json::Null ? &own : message["timestamp"].type != Json::Null ? &message["timestamp"] : nullptr;
}

// ---- a file -----------------------------------------------------------------------------------------------------------------------
class Reader {
    Transcript &t;
    Names &names;
    std::unordered_map<std::uint64_t, std::size_t> places;
    std::unordered_set<std::uint64_t> prompted;
    std::vector<std::uint64_t> open;                        // prompts without an answer

    // The time in t.stamped as the file spells it, or nothing.
    [[nodiscard]] std::string_view raw_stamp() const {
        std::string_view rest = t.stamped;
        constexpr std::string_view mark = "\"timestamp\":";
        if (!rest.starts_with(mark)) return {};
        rest = trim_left(rest.substr(mark.size()));
        if (!rest.starts_with('"')) return {};
        rest.remove_prefix(1);
        const std::size_t end = rest.find_first_of("\"\\");
        return end == std::string_view::npos || end > 64 || rest[end] != '"' ? std::string_view() : rest.substr(0, end);
    }
    void cost(const Json &line) {
        if (const std::string_view last = raw_stamp(); !last.empty()) t.stamp = clean(last);
        t.stamped.clear();
        const Json &all = line["modelUsage"], &start = line["startTime"];
        if (!all.is_object() || start.type == Json::Null || start.type == Json::Bool || start.type == Json::Array || start.type == Json::Object || str(start).empty()) return;
        Cost c;
        c.start = name_sum(str(start));
        c.session = session_of(line);
        if (t.stamp) {
            const Json when(*t.stamp);
            c.day = local_day(&when);
            c.at = moment(&when);
            if (c.day == no_day) return;
        }
        for (std::size_t i = 0; i < all.items.size(); ++i) {
            if (!all.items[i].is_object()) continue;
            std::string name = all.keys[i];
            if (lower(name).ends_with("[1m]")) name.resize(name.size() - 4);
            const std::uint32_t model = names.of(name);
            auto at = std::ranges::find(c.models, model, &std::pair<std::uint32_t, Tokens>::first);
            if (at == c.models.end()) at = c.models.insert(at, {model, {}});
            add(at->second, tokens_of(all.items[i]));
        }
        t.costs.push_back(std::move(c));
    }
    std::uint64_t session_of(const Json &line) const { return name_sum(given(line["sessionId"]) ? str(line["sessionId"]) : t.file.path); }

    void reply(const Json &line, const Json &message) {
        const Json &used = either(message["usage"], line["usage"]);
        if (!used.is_object()) return;
        const std::string id = first_text(message["id"], line["messageId"]), request = given(line["requestId"]) ? str(line["requestId"]) : "";
        const std::string key = !id.empty() ? (request.empty() ? id : id + ":" + request)
            : t.file.path + ":" + (given(line["uuid"]) ? str(line["uuid"]) : !request.empty() ? request : std::to_string(t.lines));
        const Json *when = time_in(line, message);
        const Day day = when ? local_day(when) : no_day;
        if (when && day == no_day) return;
        const std::int64_t at = when ? moment(when) : no_moment;
        const std::uint64_t session = session_of(line);
        const bool side = line["isSidechain"].type == Json::Bool && line["isSidechain"].flag;
        const auto count = [&](const std::string &name, const std::string &message_id, const std::string &model, const Json &counts, bool main) {
            const Tokens tokens = tokens_of(counts);
            if (all_of(tokens) <= 0) return;
            const std::uint32_t number = names.of(model);
            if (main && !side) {
                if (!open.empty()) for (Prompt &p : t.prompts) if (p.model == unanswered) p.model = number;
                open.clear();
            }
            const Reply r{name_sum(name), message_id.empty() ? 0 : name_sum(message_id), session, number, day, tokens, side, at};
            const auto [place, fresh] = places.try_emplace(r.key, t.replies.size());
            if (fresh) t.replies.push_back(r);
            else if (tokens[1] >= t.replies.at(place->second).tokens[1]) t.replies.at(place->second) = r;
        };
        count(key, id, first_text(message["model"], line["model"], "claude"), used, true);
        const Json &steps = used["iterations"];
        if (steps.type != Json::Array) return;
        for (std::size_t i = 0; i < steps.items.size(); ++i) {
            const Json &step = steps.items[i];
            if (!step.is_object() || !is(step["type"], "advisor_message") || !given(step["model"])) continue;
            const std::string tail = ":advisor:" + std::to_string(i);
            count(key + tail, id.empty() ? "" : id + tail, str(step["model"]), step, false);
        }
    }
    void line(const Json &all) {
        if (!all.is_object()) return;
        const Json &message = all["message"];
        if (is(all["type"], "cost-state")) return cost(all);
        if (const auto command = local_command(all)) {
            const std::uint64_t key = name_sum(*command);
            const auto held = std::ranges::find(t.prompts, key, &Prompt::key);
            if (held != t.prompts.end()) t.prompts.erase(held), std::erase(open, key);
            return;
        }
        if (is(all["type"], "user") || is(all["type"], "attachment")) {
            if (!typed_prompt(all)) return;
            const Json *when = time_in(all, message);
            const Day day = when ? local_day(when) : no_day;
            if (when && day == no_day) return;
            const std::uint64_t key = name_sum(given(all["uuid"]) ? str(all["uuid"]) : t.file.path + ":" + std::to_string(t.lines));
            if (!prompted.insert(key).second) return;
            t.prompts.push_back({key, session_of(all), day, unanswered});
            open.push_back(key);
            return;
        }
        if (is(all["type"], "assistant") || is(message["role"], "assistant")) reply(all, message);
    }
public:
    Reader(Transcript &into, Names &all) : t(into), names(all) {
        places.reserve(t.replies.size());
        for (std::size_t i = 0; i < t.replies.size(); ++i) places.emplace(t.replies[i].key, i);
        for (const Prompt &p : t.prompts) {
            prompted.insert(p.key);
            if (p.model == unanswered) open.push_back(p.key);
        }
    }
    // 0, or what went wrong.
    int read(const Fd &fd) {
        static const Marks marks({"\"usage\":", "\"user\"", "\"queued_command\"", "<local-command-std", "\"cost-state\""});
        Feed feed(fd, t.offset);
        for (Line next; feed.next(next) && next.whole;) {
            t.offset += next.size;
            ++t.lines;
            if (const std::size_t at = last_of(next.text, "\"timestamp\":"); at != std::string_view::npos) t.stamped = next.text.substr(at, 200);
            if (!marks.in(next.text)) continue;
            if (const auto all = pick(next.text, line_keys)) line(*all);
        }
        if (feed.error()) return feed.error();
        // Only the time itself is worth keeping, and that there was something else.
        if (!t.stamped.empty()) { const std::string last(raw_stamp()); t.stamped = last.empty() ? "none" : "\"timestamp\":\"" + last + "\""; }
        t.ends = ends_of(fd, t.offset);
        return 0;
    }
};

// Reads what is new into T, which is what was kept of the file, or empty. After an error T is as it was.
int read_transcript(Transcript &t, const Found &now, Names &names) {
    if (!now.there) return ENOENT;
    if (t.file.mtime == now.mtime && t.file.size == now.size && t.file.inode) return 0;
    auto fd = open_file(now.path);
    if (!fd) return fd.error().code ? fd.error().code : EISDIR;
    Transcript next;
    if (now.size > t.file.size && t.file.device == now.device && t.file.inode == now.inode && t.ends == ends_of(*fd, t.offset)) next = t;
    next.file = now;
    if (const int code = Reader(next, names).read(*fd)) return code;
    t = std::move(next);
    return 0;
}

// ---- what is kept -----------------------------------------------------------------------------------------------------------------
constexpr std::string_view kind = "claude 2";

void put_tokens(Out &out, const Tokens &tokens) { for (std::int64_t n : tokens) out.count(static_cast<std::uint64_t>(n)); }
Tokens get_tokens(In &in) {
    Tokens out{};
    for (auto &n : out) n = static_cast<std::int64_t>(in.count() % 1'000'000'000'000'000'000U);
    return out;
}

std::string packed(const std::vector<Transcript> &files, const Names &names) {
    Out out;
    out.count(names.size());
    for (std::uint32_t i = 0; i < names.size(); ++i) out.text(names[i]);
    out.count(files.size());
    for (const Transcript &t : files) {
        out.text(t.file.path);
        out.number(t.file.size), out.number(t.file.mtime), out.count(t.file.device), out.count(t.file.inode), out.whole(t.ends), out.number(t.offset), out.number(t.lines);
        out.count(t.stamp ? 1 : 0);
        if (t.stamp) out.text(*t.stamp);
        out.text(t.stamped);
        // Most lines of a file are of one session, one day and moments after the one before.
        std::uint64_t session = 0;
        Day day = 0;
        std::int64_t at = 0;
        const auto common = [&](std::uint64_t s, Day d) {
            out.count(s == session ? 0 : 1);
            if (s != session) out.whole(s);
            out.number(d - day);
            session = s, day = d;
        };
        const auto when = [&](std::int64_t moment_) {
            out.count(moment_ == no_moment ? 0 : 1);
            if (moment_ != no_moment) out.number(moment_ - at), at = moment_;
        };
        out.count(t.replies.size());
        for (const Reply &r : t.replies) {
            out.count((r.side ? 1U : 0U) | (r.id == 0 ? 2U : r.id == r.key ? 4U : 0U));
            out.whole(r.key);
            if (r.id && r.id != r.key) out.whole(r.id);
            common(r.session, r.day);
            out.count(r.model);
            put_tokens(out, r.tokens);
            when(r.at);
        }
        out.count(t.prompts.size());
        for (const Prompt &p : t.prompts) out.whole(p.key), common(p.session, p.day), out.count(std::uint64_t{p.model} + 1);
        out.count(t.costs.size());
        for (const Cost &c : t.costs) {
            out.whole(c.start), common(c.session, c.day), when(c.at);
            out.count(c.models.size());
            for (const auto &[model, tokens] : c.models) out.count(model), put_tokens(out, tokens);
        }
    }
    return out.all();
}

bool unpacked(std::string_view bytes, std::vector<Transcript> &files, Names &names) {
    In in(bytes);
    const std::size_t several = in.several(1);
    for (std::size_t i = 0; i < several; ++i) if (names.of(in.text()) != i) return false;
    const auto model = [&](std::uint64_t n) -> std::uint32_t { if (n < names.size()) return static_cast<std::uint32_t>(n); return unanswered; };
    files.resize(in.several(16));
    for (Transcript &t : files) {
        t.file.path = in.text();
        t.file.size = in.number(), t.file.mtime = in.number(), t.file.device = in.count(), t.file.inode = in.count(), t.ends = in.whole(), t.offset = in.number(), t.lines = in.number();
        if (in.count()) t.stamp = in.text();
        t.stamped = in.text();
        std::uint64_t session = 0;
        Day day = 0;
        std::int64_t at = 0;
        const auto common = [&](std::uint64_t &s, Day &d) {
            if (in.count()) session = in.whole();
            day = static_cast<Day>(stepped(day, in.number()));
            s = session, d = day;
        };
        const auto when = [&] { return in.count() ? at = stepped(at, in.number()) : no_moment; };
        t.replies.resize(in.several(15));
        for (Reply &r : t.replies) {
            const std::uint64_t how = in.count();
            r.side = how & 1U;
            r.key = in.whole();
            r.id = how & 2U ? 0 : how & 4U ? r.key : in.whole();
            common(r.session, r.day);
            r.model = model(in.count());
            r.tokens = get_tokens(in);
            r.at = when();
            if (r.model == unanswered) return false;
        }
        t.prompts.resize(in.several(10));
        for (Prompt &p : t.prompts) {
            p.key = in.whole();
            common(p.session, p.day);
            const std::uint64_t n = in.count();
            p.model = n ? model(n - 1) : unanswered;
        }
        t.costs.resize(in.several(11));
        for (Cost &c : t.costs) {
            c.start = in.whole();
            common(c.session, c.day);
            c.at = when();
            c.models.resize(in.several(5));
            for (auto &[m, tokens] : c.models) {
                m = model(in.count());
                tokens = get_tokens(in);
                if (m == unanswered) return false;
            }
        }
        if (!in.good()) return false;
    }
    return in.done();
}

}

struct Transcripts {
    Names names;
    std::vector<Transcript> files;                          // in the order of the folder: of two that say the same, the later counts
};

// For the fuzz harness: a transcript that grows by MORE between two reads counts as one that was there at once, and what is kept of
// it comes back as it was.
bool transcript_holds(const std::string &path, std::string_view more);
bool transcript_holds(const std::string &path, std::string_view more) {
    Transcripts all, whole, back;
    Transcript grown, once;
    (void)read_transcript(grown, look_at(path), all.names);
    if (!write_all(Fd(open_raw(AT_FDCWD, path, O_WRONLY | O_APPEND)), more, path)) return true;
    if (read_transcript(grown, look_at(path), all.names) || read_transcript(once, look_at(path), whole.names)) return true;
    all.files.push_back(std::move(grown)), whole.files.push_back(std::move(once));
    const std::string bytes = packed(all.files, all.names);
    return bytes == packed(whole.files, whole.names) && unpacked(bytes, back.files, back.names) && packed(back.files, back.names) == bytes;
}
bool transcripts_from(std::string_view bytes);
bool transcripts_from(std::string_view bytes) {
    Transcripts all;
    return unpacked(bytes, all.files, all.names);
}

ClaudeStore::ClaudeStore(std::string dir, bool from_scratch) : folder(std::move(dir)), projects(under(folder, "projects")), zone_(zone()), again(from_scratch) {
    if (!is_folder(projects)) return;
    for (auto &path : files_under(projects, [](const Entry &e) { return e.name.ends_with(".jsonl"); })) files.push_back(look_at(std::move(path)));
}
ClaudeStore::~ClaudeStore() = default;

std::uint64_t ClaudeStore::sum() { return quick(claude_endpoint(claude_base_url(folder)), quick(zone_, sum_of(files))); }

void ClaudeStore::rows(const std::function<void(std::string_view, const Row &)> &take, Day scan_day) {
    if (!read) {
        read = std::make_unique<Transcripts>();
        const std::string cache = own_cache(), path = cache.empty() ? "" : under(cache, "claude-" + sha1(projects).substr(0, 16));
        std::unordered_map<std::string, Transcript> kept;
        if (!path.empty() && !again && !files.empty())
            if (const auto bytes = kept_in(path, kind, zone_)) {
                std::vector<Transcript> had;
                if (unpacked(*bytes, had, read->names)) for (auto &t : had) { std::string name = t.file.path; kept.emplace(std::move(name), std::move(t)); }
                else read->names = {};
            }
        bool changed = kept.size() != files.size();
        std::size_t bad = 0;
        std::string examples;
        for (const Found &file : files) {
            Transcript t;
            const auto had = kept.find(file.path);
            if (had != kept.end()) t = std::move(had->second);
            changed = changed || t.file.size != file.size || t.file.mtime != file.mtime;
            const bool known = t.file.inode;
            if (const int code = read_transcript(t, file, read->names)) {
                if (++bad <= 3) examples += (examples.empty() ? "" : "; ") + file.path + ": " + std::generic_category().message(code);
                if (!known) continue;                       // else what was known of it counts until it can be read again
            }
            read->files.push_back(std::move(t));
        }
        if (bad) {
            whole = false;
            note("Ignoring " + std::to_string(bad) + " unreadable Claude project files (examples: " + examples + ")");
        }
        if (changed && !path.empty() && !read->files.empty())
            if (auto done = keep_in(path, kind, zone_, packed(read->files, read->names)); !done) warn("claude", "could not write the index: " + done.error().text);
    }
    const Names &names = read->names;
    const std::string endpoint = claude_endpoint(claude_base_url(folder));
    std::vector<std::string> owners;
    for (std::uint32_t i = 0; i < names.size(); ++i) owners.push_back(claude_owner(&names[i], endpoint));
    const std::string nobody = claude_owner(nullptr, endpoint);
    const auto owner = [&](std::uint32_t model) -> const std::string & { return model == unanswered ? nobody : owners.at(model); };
    const auto name = [&](std::uint32_t model) { return model == unanswered ? std::string_view() : std::string_view(names[model]); };
    const auto give = [&](std::uint32_t model, Day day, std::uint64_t session, const Tokens &tokens, std::int64_t prompts) {
        if (!owner(model).empty()) take(owner(model), {day ? day : scan_day, session, name(model), tokens, prompts});
    };

    // One reply stands in several files where a session was continued in another: the fullest counts, of equal ones the last.
    struct Seen { const Reply *reply; std::int64_t first; };
    std::size_t total = 0;
    for (const auto &t : read->files) total += t.replies.size();
    std::unordered_map<std::uint64_t, Seen> seen;
    seen.reserve(total);
    std::unordered_set<std::uint64_t> active;
    const auto present = [&](Day day, std::uint64_t session, std::uint32_t model) {
        if (active.insert((session ^ static_cast<std::uint64_t>(day)) * 0x9e3779b97f4a7c15U ^ model).second) give(model, day, session, {}, 0);
    };
    for (const auto &t : read->files)
        for (const Reply &r : t.replies) {
            present(r.day, r.session, r.model);
            const auto [at, fresh] = seen.try_emplace(r.key, Seen{&r, INT64_MAX});
            if (r.at != no_moment) at->second.first = std::min(at->second.first, r.at);
            if (!fresh && r.tokens[1] >= at->second.reply->tokens[1]) at->second.reply = &r;
        }
    const auto same = [](const Reply &r) {
        std::uint64_t sum = r.id ^ r.session;
        for (std::int64_t n : r.tokens) sum = (sum ^ static_cast<std::uint64_t>(n)) * 0x9e3779b97f4a7c15U ^ sum >> 31;
        return sum;
    };
    std::unordered_set<std::uint64_t> parents;
    parents.reserve(seen.size());
    for (const auto &[key, s] : seen) if (s.reply->id && !s.reply->side) parents.insert(same(*s.reply));
    std::vector<const Seen *> replies;
    replies.reserve(seen.size());
    for (const auto &[key, s] : seen) {
        if (s.reply->side && parents.contains(same(*s.reply))) continue;
        replies.push_back(&s);
        give(s.reply->model, s.reply->day, s.reply->session, s.reply->tokens, 0);
    }

    // What a session counted itself and no transcript shows.
    std::map<std::uint64_t, std::vector<const Cost *>> lineages;
    for (const auto &t : read->files) for (const Cost &c : t.costs) lineages[c.start].push_back(&c);
    if (!lineages.empty()) {
        struct Spent { std::int64_t at; std::uint32_t model; const Tokens *tokens; };
        std::unordered_map<std::uint64_t, std::vector<Spent>> by_session;
        for (const Seen *s : replies) by_session[s->reply->session].push_back({s->first == INT64_MAX ? INT64_MIN : s->first, s->reply->model, &s->reply->tokens});
        std::map<std::tuple<Day, std::uint64_t, std::uint32_t>, Tokens> missing;
        for (auto &[start, events] : lineages) {
            std::set<std::uint64_t> sessions;
            for (const Cost *c : events) sessions.insert(c->session);
            std::vector<Spent> spent;
            for (std::uint64_t s : sessions) if (const auto at = by_session.find(s); at != by_session.end()) spent.insert(spent.end(), at->second.begin(), at->second.end());
            std::ranges::stable_sort(spent, {}, &Spent::at);
            const auto until = [](const Cost *c) { return c->at == no_moment ? INT64_MAX : c->at; };
            std::ranges::stable_sort(events, {}, until);
            std::map<std::uint32_t, Tokens> replied, counted;
            Tokens all{};
            std::size_t at = 0;
            for (const Cost *c : events) {
                for (; at < spent.size() && spent[at].at <= until(c); ++at)
                    add(replied[spent[at].model], *spent[at].tokens), add(all, *spent[at].tokens);
                std::vector<std::pair<std::uint32_t, Tokens>> beyond;
                for (const auto &[model, tokens] : c->models) {
                    Tokens over{};
                    const auto had = replied.find(model);
                    for (std::size_t k = 0; k < 4; ++k) over.at(k) = std::max<std::int64_t>(0, tokens.at(k) - (had == replied.end() ? 0 : had->second.at(k)));
                    beyond.emplace_back(model, over);
                }
                for (std::size_t k = 0; k < 4; ++k) {
                    std::int64_t room = -all.at(k), claimed = 0;
                    for (const auto &[model, tokens] : c->models) add(room, tokens.at(k));
                    for (const auto &[model, over] : beyond) add(claimed, over.at(k));
                    room = std::max<std::int64_t>(0, room);
                    __extension__ using Wide = __int128;
                    if (claimed > room) for (auto &[model, over] : beyond) over.at(k) = static_cast<std::int64_t>(Wide{over.at(k)} * room / claimed);
                }
                for (const auto &[model, over] : beyond) {
                    Tokens &done = counted[model], fresh{};
                    for (std::size_t k = 0; k < 4; ++k) fresh.at(k) = std::max<std::int64_t>(0, over.at(k) - done.at(k)), done.at(k) = std::max(done.at(k), over.at(k));
                    if (std::ranges::any_of(fresh, [](std::int64_t n) { return n > 0; }))
                        add(missing[{c->day, c->session, model}], fresh);
                }
            }
        }
        for (const auto &[what, tokens] : missing) give(std::get<2>(what), std::get<0>(what), std::get<1>(what), tokens, 0);
    }

    std::unordered_set<std::uint64_t> typed;
    for (const auto &t : read->files)
        for (const Prompt &p : t.prompts) {
            present(p.day, p.session, p.model);
            if (typed.insert(p.key).second) give(p.model, p.day, p.session, {}, 1);
        }
}

}
