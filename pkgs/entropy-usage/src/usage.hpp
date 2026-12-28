// Author: etonedemid
// The numbers in the bar's agents widget (docs/usage.md): what the parts of this program share.
#pragma once
#include "feed.hpp"
#include "python.hpp"
#include "store.hpp"
#include <entropy/run.hpp>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace usage {

using List = std::vector<std::string>;
using Words = std::span<const std::string>;
using entropy::environment;
using std::chrono::milliseconds;
using std::chrono::seconds;

void note(std::string_view text);                           // to stderr, a line
void warn(std::string_view agent, std::string_view text);   // "entropy-agent-usage-NAME: TEXT"

// -- places, spelled as the scripts spell them: their names in the cache are sums of these
std::string home();
std::string under(const std::string &folder, std::string_view name);
std::string stripped(const char *name);                     // an environment variable without spaces around it
std::string config_home();
std::string data_home();
std::string state_home();
std::string agents_state();                                 // ~/.local/state/entropy/agents
std::string cache_root();                                   // ~/.cache/entropy/agent-usage, made; "" when it cannot be
std::string own_cache();                                    // ~/.cache/entropy/usage, made; "" when it cannot be
std::string claude_dir();
std::string codex_home();
std::string opencode_db();
std::vector<std::string> pi_roots();
std::string pi_agent_dir();
std::string omp_agent_dir();
std::string find_command(const std::string &name);          // also where npm, pip and mise put programs
std::string search_path();
Json read_object(const std::string &path);                  // {} where there is no such thing

// -- one count of tokens, or of prompts
using Tokens = std::array<std::int64_t, 4>;                 // read, written, from the cache, into the cache
// Sums stop at the end of their type: a broken store can say anything.
constexpr std::int64_t plus(std::int64_t a, std::int64_t b) { std::int64_t out = 0; return !__builtin_add_overflow(a, b, &out) ? out : b < 0 ? INT64_MIN : INT64_MAX; }
constexpr void add(std::int64_t &to, std::int64_t more) { to = plus(to, more); }
inline void add(Tokens &to, const Tokens &more) { for (std::size_t k = 0; k < to.size(); ++k) add(to.at(k), more.at(k)); }
constexpr std::int64_t all_of(const Tokens &tokens) { std::int64_t out = 0; for (std::int64_t n : tokens) add(out, n); return out; }
struct Row {
    Day day = no_day;
    std::uint64_t session = 0;                              // 0: none
    std::string_view model;
    Tokens tokens{};
    std::int64_t prompts = 0;
};
using Take = std::function<void(const Row &)>;
std::uint64_t name_sum(std::string_view text);              // never 0
Tokens tokens_of(const Json &usage);                        // in Claude Code's words

class Stats {
    struct Model { std::string name; Tokens tokens{}; };
    Day now;
    std::array<Day, 7> days{};
    std::array<std::int64_t, 7> recent{};
    std::int64_t prompts = 0, today_prompts = 0, today_tokens = 0;
    std::unordered_set<std::uint64_t> sessions, today_sessions;
    std::set<Day> active;
    std::vector<Model> models;
    std::vector<std::pair<std::string, std::int64_t>> today_models;
public:
    explicit Stats(Day today_);
    void add(const Row &row, std::string_view model);
    [[nodiscard]] Json snapshot() const;
    [[nodiscard]] bool empty() const { return prompts == 0 && models.empty(); }
    [[nodiscard]] std::int64_t total_prompts() const { return prompts; }
};
Json base_record(std::string_view id, std::string_view name);

// Names that come again and again, by number.
class Names {
    std::vector<std::string> all;
    std::unordered_map<std::string, std::uint32_t> numbers;
public:
    std::uint32_t of(const std::string &name);
    const std::string &operator[](std::uint32_t n) const { return all.at(n); }
    [[nodiscard]] std::size_t size() const { return all.size(); }
};

// -- routes.cpp: whose model it is
struct Codex {                                              // what Codex' settings say about its providers
    std::map<std::string, std::string> urls;
    [[nodiscard]] std::string url(std::string_view name) const;
};
std::string endpoint_owner(std::string_view url);           // a provider, "local" or ""
bool self_hosted(std::string_view url);
bool cloud_model(std::string_view model);
std::string claude_base_url(const std::string &folder);
std::string claude_endpoint(std::string_view base_url);
std::string claude_owner(const std::string *model, std::string_view endpoint);      // "": nobody's
Codex codex_routes();                                       // and remembers them, as the scripts do
bool codex_native_key(std::string_view provider);
std::string codex_route_owner(std::string_view provider, std::string_view model, const Codex &routes);
Json codex_match(const Codex &routes);
std::optional<Json> toml(std::string_view text);            // toml.cpp: nothing when it is none

// -- the stores of the tools. Each knows a sum of what lies there now; the rows are read when they are asked for.
class Store {
public:
    Store() = default;
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    virtual ~Store() = default;
    virtual std::uint64_t sum() = 0;
    [[nodiscard]] bool complete() const { return whole; }
protected:
    bool whole = true;
};

struct Transcripts;                                         // claude.cpp
class ClaudeStore : public Store {
    std::string folder, projects, zone_;
    std::vector<Found> files;
    std::unique_ptr<Transcripts> read;
    bool again;
public:
    ClaudeStore(std::string dir, bool from_scratch);
    ~ClaudeStore() override;
    std::uint64_t sum() override;
    [[nodiscard]] bool any() const { return !files.empty(); }
    void rows(const std::function<void(std::string_view owner, const Row &)> &take, Day scan_day);
};

struct Rollouts;                                            // codex.cpp
class CodexStore : public Store {
    std::string home_, zone_;
    std::vector<Found> files;
    std::unique_ptr<Rollouts> read;
    bool again;
public:
    explicit CodexStore(bool from_scratch);
    ~CodexStore() override;
    std::uint64_t sum() override;
    // Prompts come in the same row as the tokens.
    void rows(const std::function<void(std::string_view provider, const Row &)> &take);
};

struct Sessions;                                            // pi.cpp
class PiStore : public Store {
    std::vector<std::string> roots;
    std::string zone_;
    std::vector<std::pair<std::size_t, Found>> files;       // with the root it lies under
    std::unique_ptr<Sessions> read;
    bool again;
    void load();
public:
    // PROVIDER, MODEL, and whether it went through Codex' own interface.
    using Accept = std::function<bool(std::string_view provider, std::string_view model, bool codex)>;
    explicit PiStore(bool from_scratch);
    ~PiStore() override;
    std::uint64_t sum() override;
    void rows(const Accept &accept, const Take &take, Day scan_day);
    std::set<std::string> providers();                      // "provider\nmodel" of all there are
};

struct Messages;                                            // opencode.cpp
class OpencodeStore : public Store {
    std::string path;
    std::uint64_t looked = 1;
    std::unique_ptr<Messages> read;
    void load();
public:
    using Accept = std::function<bool(std::string_view provider, std::string_view model)>;
    OpencodeStore();
    ~OpencodeStore() override;
    std::uint64_t sum() override;
    void rows(const Accept &accept, const Take &take, Day scan_day);
    std::set<std::string> providers();
};
// The credentials that opencode keeps in its database.
struct Credential { std::string token, org; bool console = false; double expires = 0; };
std::vector<Credential> opencode_credentials();             // of its own two services, in its order
std::set<std::string> opencode_integrations(bool &readable);    // every service there is an active one for

class McodeStore : public Store {                           // MiniMax Code
    std::string root;
    std::vector<Found> files;
    std::map<std::string, std::string> routes;
public:
    McodeStore();
    std::uint64_t sum() override;
    void rows(const std::function<void(std::string_view owner, const Row &)> &take);
};

// -- limits.cpp: what the providers said last, shared with the scripts
class LimitsCache {
    std::string path;
public:
    Json data;
    std::int64_t fetched_at = 0;
    Json limits = Json::array();
    explicit LimitsCache(std::string file);
    static std::string named(std::string_view agent, std::string_view identity);
    [[nodiscard]] bool younger_than(std::int64_t s) const;
    [[nodiscard]] bool fresh(bool force, bool allow_empty = false) const;
    [[nodiscard]] const std::string &file() const { return path; }
    std::int64_t save(std::string_view agent, const Json &found, bool only_if_newer, const std::vector<std::pair<std::string, Json>> &more = {});
};
bool write_json(const std::string &path, std::string_view text);        // beside, 0644
class QuietLock {                                           // the scripts' exclusive_lock: where the file cannot be trusted, none
    entropy::Fd fd;
public:
    explicit QuietLock(const std::string &path);
};
struct Account { Json entry; bool active = false; std::int64_t threshold = 95; };
std::vector<Account> registered_accounts(std::string_view agent);
struct Limits {
    Json limits = Json::array();
    std::string tier, status, help = {};
    bool live = false, retry = false, stale = false;
    std::int64_t fetched_at = 0;
    Json reset_credits;
};
Json account_entry(const Account &account, const Limits &limits, const std::string &plan);

// -- http.cpp
struct Answered {
    int status = 0;                                         // 0: no answer, or none that counts
    bool transport = false;                                 // nobody was reached
    std::string retry_after;
    std::optional<Json> body;
};
Answered ask(const std::string &address, const std::vector<std::pair<std::string, std::string>> &headers);

// ---- one refresh ------------------------------------------------------------------------------------------------------------------
struct Options {
    bool force = false, limits_only = false;
    double cache_seconds = 20;
    [[nodiscard]] double age() const { return force ? 0 : limits_only ? 900 : cache_seconds; }
};

// The stores and what was found in them, once for all agents of a refresh.
class Refresh {
    struct Part;
    std::unique_ptr<Part> part;
public:
    explicit Refresh(Options how);
    ~Refresh();
    Refresh(const Refresh &) = delete;
    Refresh &operator=(const Refresh &) = delete;
    const Options options;
    const Day day;
    Json stats(std::string_view agent);                     // of claude, codex, opencode and local
    bool routed(std::string_view agent);                    // is there a row of this provider's in Claude Code, Codex or MiniMax Code?
    const std::set<std::string> &pi();                      // "provider\nmodel" in the sessions of pi and omp
    const std::set<std::string> &opencode();
    bool doubt();                                           // something there could not be read
};

// The record of one agent as the script would print it, or nothing where only the script can tell.
std::optional<std::string> claude_record(Refresh &refresh);
std::optional<std::string> codex_record(Refresh &refresh);
std::optional<std::string> opencode_record(Refresh &refresh);
std::optional<std::string> local_record(Refresh &refresh);
bool harness_there();                                       // sessions of Hermes, Kimi, Qwen Code or Vibe
std::optional<std::string> absent_record(std::string_view agent, Refresh &refresh);
std::optional<std::string> record(std::string_view agent, Refresh &refresh);
Json claude_fallback(const std::string &folder, std::string_view endpoint, Day day, const Stats &shared);     // where there is no transcript

int collector(std::string_view agent, Words words);
int update(Words words);

}
