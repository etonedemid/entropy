// Author: etonedemid
// opencode's database: a message for each step, with what it used. One prompt can take many steps, and a step belongs to the prompt
// it names. Only read, never written. The rules of collectors.py.
#include "usage.hpp"
#include <algorithm>
#include <sqlite3.h>

using namespace entropy;

namespace usage {
namespace {

class Database {
    struct Close { void operator()(sqlite3 *open) const { sqlite3_close(open); } };
    struct Finish { void operator()(sqlite3_stmt *s) const { sqlite3_finalize(s); } };
    std::unique_ptr<sqlite3, Close> db;
    std::unique_ptr<Deadline> until = std::make_unique<Deadline>(seconds(120));
    bool fine = true;
public:
    explicit Database(const std::string &path) {
        sqlite3 *opened = nullptr;
        fine = sqlite3_open_v2(path.c_str(), &opened, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) == SQLITE_OK;
        db.reset(opened);
        if (!fine) return;
        sqlite3_busy_timeout(db.get(), 2000);
        sqlite3_progress_handler(db.get(), 100'000, [](void *deadline) -> int { return static_cast<const Deadline *>(deadline)->over(); }, until.get());
        ask("PRAGMA query_only = ON", [](auto &) {});
    }
    class Line {
        sqlite3_stmt *s;
    public:
        explicit Line(sqlite3_stmt *of) : s(of) {}
        [[nodiscard]] bool null(int column) const { return sqlite3_column_type(s, column) == SQLITE_NULL; }
        [[nodiscard]] std::string_view text(int column) const {     // good until the next line
            const void *start = sqlite3_column_blob(s, column);
            return start ? std::string_view(static_cast<const char *>(start), static_cast<std::size_t>(sqlite3_column_bytes(s, column))) : std::string_view();
        }
        [[nodiscard]] std::string word(int column) const { return sqlite3_column_text(s, column) ? std::string(text(column)) : "None"; }
        [[nodiscard]] double real(int column) const { return sqlite3_column_double(s, column); }
        // As json.loads would have it: a number or a text.
        [[nodiscard]] Json value(int column) const {
            switch (sqlite3_column_type(s, column)) {
            case SQLITE_NULL: return {};
            case SQLITE_INTEGER: return static_cast<long long>(sqlite3_column_int64(s, column));
            case SQLITE_FLOAT: return usage::real(sqlite3_column_double(s, column));
            default: return word(column);
            }
        }
    };
    template <class F> bool ask(const std::string &query, F each) {
        if (!fine) return false;
        sqlite3_stmt *made = nullptr;
        const int code = sqlite3_prepare_v2(db.get(), query.c_str(), -1, &made, nullptr);
        const std::unique_ptr<sqlite3_stmt, Finish> statement(made);
        if (code != SQLITE_OK) return fine = false;
        Line line(statement.get());
        int step;
        while ((step = sqlite3_step(statement.get())) == SQLITE_ROW) each(line);
        return fine = step == SQLITE_DONE;
    }
    std::set<std::string> tables() {
        std::set<std::string> out;
        ask("SELECT name FROM sqlite_master WHERE type = 'table'", [&](const Database::Line &line) { out.insert(line.word(0)); });
        return out;
    }
    std::set<std::string> columns(const std::string &table) {
        std::set<std::string> out;
        ask("PRAGMA table_info(" + table + ")", [&](const Database::Line &line) { out.insert(line.word(1)); });
        return out;
    }
    [[nodiscard]] bool good() const { return fine; }
};

bool has(const std::set<std::string> &all, std::initializer_list<const char *> names) { return std::ranges::all_of(names, [&](const char *n) { return all.contains(n); }); }

constexpr std::array cache_keys = std::to_array<Want>({{"read"}, {"write"}});
constexpr std::array token_keys = std::to_array<Want>({{"input"}, {"output"}, {"reasoning"}, {"cache", cache_keys}});
constexpr std::array model_keys = std::to_array<Want>({{"providerID"}, {"id"}, {"modelID"}});
constexpr std::array time_keys = std::to_array<Want>({{"created"}});
constexpr std::array message_keys = std::to_array<Want>({{"role"}, {"providerID"}, {"modelID"}, {"model", model_keys}, {"tokens", token_keys}, {"time", time_keys}, {"parentID"}, {"summary"}, {"mode"}});

std::string text_or(const Json &value) { return given(value) ? str(value) : std::string(); }

struct Message {
    std::string id, parent;
    std::uint32_t session = 0, provider = 0, model = 0;
    bool user = false;
    bool compacted = false;                                 // a summary, which no prompt asked for
    bool late = false;                                      // older than its session: copied from another one
    Day day = no_day;
    std::int64_t at = 0;
    Json created;
    Tokens tokens{};
    // Of the newer table only
    bool one_turn = false;                                  // it answers for itself
    bool may_be_empty = false;
    std::optional<Day> typed;
};

}

struct Messages {
    Names names, sessions;
    std::vector<Message> newer, older;                      // by the table they are in
    std::set<std::uint32_t> children;                       // sessions a session started
    std::map<std::pair<std::uint32_t, std::string>, std::string> firsts;            // a prompt, and its first step that used something
    struct Steps { std::string first; bool compacted = false; };
    std::map<std::pair<std::uint32_t, std::string>, Steps> steps;                   // and its first step at all
    std::set<std::string> providers;
};

namespace {

std::optional<Message> message_of(std::string_view data, std::string_view type, const Json &created, double since, Messages &all) {
    const auto entry = pick(data, message_keys);
    if (!entry || !entry->is_object()) return std::nullopt;
    Message m;
    const std::string role = given((*entry)["role"]) ? str((*entry)["role"]) : std::string(type);
    if (role != "assistant" && role != "user" && (role != "compaction" || type.empty())) return std::nullopt;    // the older table has no type, and no compactions
    m.user = role == "user";
    const Json &nested = (*entry)["model"], &tokens = (*entry)["tokens"], &cache = tokens["cache"];
    const std::string provider = text_or(either((*entry)["providerID"], nested["providerID"])), model = text_or(either((*entry)["modelID"], either(nested["id"], nested["modelID"])));
    m.provider = all.names.of(provider), m.model = all.names.of(model);
    if (!provider.empty()) all.providers.insert(provider + "\n" + model);
    if (!((*entry)["role"].is_string() && (*entry)["role"].text == "user"))
        m.tokens = {token_count(tokens["input"]), token_count(tokens["output"]) + token_count(tokens["reasoning"]), token_count(cache["read"]), token_count(cache["write"])};
    m.created = (*entry)["time"]["created"];
    m.at = number(m.created);
    m.late = m.at && m.at < rounded(since);
    m.day = local_day(m.created.type == Json::Null ? &created : &m.created);
    if ((*entry)["parentID"].is_string()) m.parent = (*entry)["parentID"].text;
    m.compacted = ((*entry)["summary"].type == Json::Bool && (*entry)["summary"].flag) || ((*entry)["mode"].is_string() && (*entry)["mode"].text == "compaction");
    return m;
}

bool read_all(const std::string &path, Messages &all) {
    Database db(path);
    const auto tables = db.tables();
    const auto session = tables.contains("session") ? db.columns("session") : std::set<std::string>();
    if (has(session, {"id", "parent_id"})) db.ask("SELECT id FROM session WHERE parent_id IS NOT NULL", [&](const Database::Line &line) { all.children.insert(all.sessions.of(line.word(0))); });

    const auto newer = tables.contains("session_message") ? db.columns("session_message") : std::set<std::string>();
    if (has(newer, {"id", "session_id", "type", "data"})) {
        const bool timed = newer.contains("time_created");
        const std::string order = newer.contains("seq") ? "seq" : timed ? "time_created" : "";
        std::set<std::uint32_t> asked;
        std::map<std::string, Day> replies;
        if (!order.empty())
            db.ask("SELECT u.session_id, (SELECT a.id FROM session_message a WHERE a.session_id = u.session_id AND a.type = 'assistant' AND (a." + order + " > u." + order + " OR (a." + order + " = u." + order
                       + " AND a.id > u.id)) ORDER BY a." + order + ", a.id LIMIT 1), CASE WHEN json_valid(u.data) THEN json_extract(u.data, '$.time.created') END, " + (timed ? "u.time_created" : "NULL")
                       + " FROM session_message u WHERE u.type = 'user' ORDER BY u." + order + ", u.id",
                   [&](const Database::Line &line) {
                       asked.insert(all.sessions.of(line.word(0)));
                       if (line.null(1)) return;
                       const Json own = line.value(2), row = line.value(3);
                       replies.try_emplace(line.word(1), local_day(own.type == Json::Null ? &row : &own));
                   });
        std::string from = "session_message m", only;
        if (timed && tables.contains("session_v2") && has(db.columns("session_v2"), {"id", "fork_session_id", "time_created"}))
            from += " LEFT JOIN session_v2 s ON s.id = m.session_id", only = " AND (s.fork_session_id IS NULL OR m.time_created >= s.time_created)";
        db.ask("SELECT m.id, m.session_id, m.type, " + std::string(timed ? "m.time_created" : "NULL") + ", m.data FROM " + from + " WHERE m.type IN ('assistant', 'compaction') AND m.data LIKE '%\"providerID\"%'" + only, [&](const Database::Line &line) {
            const std::string type = line.word(2);
            auto m = message_of(line.text(4), type, line.value(3), 0, all);
            if (!m || m->user) return;
            m->id = line.word(0), m->session = all.sessions.of(line.word(1));
            const bool asks = asked.contains(m->session);
            const auto reply = replies.find(m->id);
            m->one_turn = type != "compaction" && !(asks && reply == replies.end());
            m->may_be_empty = m->one_turn && asks;
            if (reply != replies.end() && reply->second != no_day) m->typed = reply->second;
            all.newer.push_back(std::move(*m));
        });
    }

    const auto older = tables.contains("message") ? db.columns("message") : std::set<std::string>();
    if (has(older, {"session_id", "data"})) {
        const std::string id = older.contains("id") ? "m.id" : "m.rowid";
        const bool dated = has(session, {"id", "time_created"});
        // Oldest first where the order says which step was the first.
        std::vector<std::pair<Json, std::size_t>> times;
        db.ask("SELECT " + id + ", m.session_id, m.data, " + (dated ? "s.time_created" : "NULL") + ", " + (older.contains("time_created") ? "m.time_created" : "NULL") + " FROM message m"
                   + (dated ? " LEFT JOIN session s ON s.id = m.session_id" : "") + " WHERE m.data LIKE '%\"role\"%'",
               [&](const Database::Line &line) {
                   const Json since = line.value(3);
                   auto m = message_of(line.text(2), "", {}, static_cast<double>(number(since)), all);
                   if (!m) return;
                   m->id = line.word(0), m->session = all.sessions.of(line.word(1));
                   times.emplace_back(line.value(4), all.older.size());
                   all.older.push_back(std::move(*m));
               });
        // SQLite's order: nothing, then numbers, then texts.
        const auto rank = [](const Json &v) { return std::tuple(v.type == Json::Null ? 0 : v.is_number() ? 1 : 2, v.num(), v.is_string() ? v.text : std::string()); };
        std::vector<const Message *> spent;
        for (const Message &m : all.older) if (!m.user && !m.parent.empty() && !m.compacted) spent.push_back(&m);
        std::ranges::sort(spent, [&](const Message *a, const Message *b) { return std::tuple(rank(a->created), a->id) < std::tuple(rank(b->created), b->id); });
        for (const Message *m : spent)
            if (m->tokens != Tokens{} && m->day != no_day && !m->late) all.firsts.try_emplace({m->session, m->parent}, m->id);
        std::ranges::sort(times, [&](const auto &a, const auto &b) { return std::tuple(rank(a.first), all.older[a.second].id) < std::tuple(rank(b.first), all.older[b.second].id); });
        for (const auto &[time, n] : times) {
            const Message &m = all.older[n];
            if (m.user) continue;
            auto &steps = all.steps[{m.session, m.parent}];
            if (steps.first.empty()) steps.first = m.id;
            steps.compacted = steps.compacted || m.compacted;
        }
    }
    return db.good();
}

}

// Looked at before it is read: what opencode writes after that shows in the next sum. Its newest messages lie beside the file itself,
// not beside a link to it.
OpencodeStore::OpencodeStore() : path(opencode_db()) {
    if (!is_file(path)) { path.clear(); return; }
    const std::string real = resolved(path);
    looked = quick(zone(), sum_of({look_at(path), look_at(real), look_at(real + "-wal")}));
}
OpencodeStore::~OpencodeStore() = default;
std::uint64_t OpencodeStore::sum() { return looked; }
void OpencodeStore::load() {
    if (read) return;
    read = std::make_unique<Messages>();
    if (!path.empty()) whole = read_all(path, *read);
}
std::set<std::string> OpencodeStore::providers() { load(); return read->providers; }

void OpencodeStore::rows(const Accept &accept, const Take &take, Day scan_day) {
    load();
    const Messages &all = *read;
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> known;
    const auto ours = [&](const Message &m) {
        const auto [at, fresh] = known.try_emplace({m.provider, m.model}, false);
        if (fresh) at->second = accept(all.names[m.provider], all.names[m.model]);
        return at->second;
    };
    struct Taken { const Message *message; Day day; Tokens tokens; std::optional<std::string> turn; };
    std::vector<Taken> rows;
    std::unordered_set<std::string> seen;
    const auto alone = [](const std::string &id) { return "message\n" + id; };
    for (const Message &m : all.newer) {
        if (!ours(m) || m.day == no_day) continue;
        const bool none = m.tokens == Tokens{};
        if ((none && !m.may_be_empty) || !seen.insert(m.id).second || (none && !m.typed)) continue;
        rows.push_back({&m, none ? *m.typed : m.day, m.tokens, m.one_turn && !all.children.contains(m.session) ? std::optional(alone(m.id)) : std::nullopt});
    }
    for (const Message &m : all.older) {
        if (m.user || m.late || !ours(m) || m.tokens == Tokens{} || m.day == no_day || !seen.insert(m.id).second) continue;
        std::optional<std::string> turn;
        if (m.compacted || all.children.contains(m.session)) turn.reset();
        else if (m.parent.empty()) turn = alone(m.id);
        else if (const auto first = all.firsts.find({m.session, m.parent}); first == all.firsts.end() || first->second == m.id) turn = "asked\n" + std::to_string(m.session) + "\n" + m.parent;
        rows.push_back({&m, m.day, m.tokens, std::move(turn)});
    }
    // A prompt whose steps used nothing, or nothing of ours, is one all the same.
    for (const Message &m : all.older) {
        if (!m.user || m.late || all.children.contains(m.session) || !ours(m) || all.firsts.contains({m.session, m.id})) continue;
        const auto steps = all.steps.find({m.session, m.id});
        if (steps == all.steps.end() || steps->second.compacted || seen.contains(steps->second.first) || m.day == no_day) continue;
        seen.insert(steps->second.first);
        rows.push_back({&m, m.day, {}, "prompt\n" + m.id + "\n" + std::to_string(m.session)});
    }
    std::unordered_map<std::string, std::size_t> first;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!rows[i].turn) continue;
        const auto [at, fresh] = first.try_emplace(*rows[i].turn, i);
        if (!fresh && std::tie(rows[i].message->at, rows[i].message->id) < std::tie(rows[at->second].message->at, rows[at->second].message->id)) at->second = i;
    }
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Taken &r = rows[i];
        const bool prompt = r.turn && first.at(*r.turn) == i;
        take({r.day == on_scan ? scan_day : r.day, name_sum("opencode:" + all.sessions[r.message->session]), all.names[r.message->model], r.tokens, prompt ? 1 : 0});
    }
}

std::vector<Credential> opencode_credentials() {
    std::vector<Credential> out;
    const std::string path = opencode_db();
    if (!is_file(path)) return out;
    Database db(path);
    static constexpr std::array metadata = std::to_array<Want>({{"orgID"}});
    static constexpr std::array keys = std::to_array<Want>({{"type"}, {"key"}, {"access"}, {"expires"}, {"metadata", metadata}});
    db.ask("SELECT value FROM credential WHERE active = 1 AND integration_id IN ('opencode-go', 'opencode') ORDER BY integration_id = 'opencode-go' DESC, time_updated DESC", [&](const Database::Line &line) {
        const auto value = pick(line.text(0), keys);
        if (!value || !value->is_object()) return;
        const bool key = (*value)["type"].is_string() && (*value)["type"].text == "key", oauth = (*value)["type"].is_string() && (*value)["type"].text == "oauth";
        const std::string token(strip(text_or((*value)[key ? "key" : "access"])));
        if (token.empty() || !(key || oauth)) return;
        if (oauth && std::ranges::any_of(out, &Credential::console)) return;
        out.push_back({token, oauth ? std::string(strip(text_or((*value)["metadata"]["orgID"]))) : "", oauth, static_cast<double>(number((*value)["expires"]))});
    });
    if (!db.good()) out.clear();
    return out;
}

std::set<std::string> opencode_integrations(bool &readable) {
    std::set<std::string> out;
    const std::string path = opencode_db();
    if (!is_file(path)) { readable = !exists(path); return out; }
    Database db(path);
    if (db.tables().contains("credential")) db.ask("SELECT DISTINCT integration_id FROM credential WHERE active = 1", [&](const Database::Line &line) { out.insert(line.word(0)); });
    readable = db.good();
    return out;
}

// For the fuzz harness: one message of the database.
bool message_holds(std::string_view data);
bool message_holds(std::string_view data) {
    Messages all;
    const auto m = message_of(data, "assistant", {}, 0, all);
    return !m || std::ranges::all_of(m->tokens, [](std::int64_t n) { return n >= 0; });
}

}
