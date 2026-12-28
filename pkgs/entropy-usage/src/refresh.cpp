// Author: etonedemid
// One refresh: every store is looked at once, whatever number of agents asks, and read only where it changed since the last time.
#include "usage.hpp"
#include <algorithm>
#include <mutex>

using namespace entropy;

namespace usage {
namespace {

constexpr std::string_view version = "1";

std::string hex(std::uint64_t n) {
    std::string out;
    for (unsigned shift = 64; shift > 0; shift -= 4) out += "0123456789abcdef"[n >> (shift - 4) & 15U];
    return out;
}
std::uint64_t mix(std::uint64_t a, std::uint64_t b) { return quick(hex(a), b); }

// ---- local models -------------------------------------------------------------------------------------------------------------------
const std::set<std::string_view> known_local{"entropy-local", "gpt4all", "jan", "koboldcpp", "llama-cpp", "llamacpp", "llamafile", "lm-studio", "lmstudio", "local", "localai", "mlx", "ollama", "omarchy-local", "openai-local", "oss",
    "sglang", "tabby", "text-generation-webui", "vllm"};
const std::set<std::string_view> claimed{"anthropic", "deepseek", "devin", "fireworks", "fireworks-ai", "kimi-coding", "kimi-code", "kimi-code-plan-global", "kimi-code-plan-cn", "moonshotai", "moonshotai-cn", "moonshot",
    "google-antigravity", "kimchi", "kimchi-dev", "kimchi-experimental", "meta", "muse-code", "minimax", "minimax-cn", "minimax-coding-plan", "minimax-cn-coding-plan", "mistral", "ollama-cloud", "openai", "openai-codex",
    "opencode", "opencode-go", "openrouter", "alibaba-coding-plan", "alibaba-coding-plan-cn", "alibaba-token-plan", "alibaba-token-plan-cn", "qwen-token-plan", "qwen-token-plan-cn", "qwen-token-plan-individual", "qwen-portal",
    "synthetic", "zai", "zhipu", "zai-coding-cn", "zai-coding-plan", "zhipu-coding-plan", "zhipuai", "zhipuai-coding-plan"};

std::set<std::string> local_ids(const Codex &routes) {
    std::set<std::string> all(known_local.begin(), known_local.end()), out;
    const Json settings = read_object(under(config_home(), "entropy/agents/local.json"));
    if (settings["providers"].type == Json::Array)
        for (const Json &name : settings["providers"].items) if (name.is_string() && !strip(name.text).empty()) all.insert(lower(strip(name.text)));
    for (const auto &[id, url] : routes.urls) if (!url.empty() && !codex_native_key(id) && self_hosted(url)) all.insert(id);
    for (const auto &id : all) if (!claimed.contains(id) && !id.starts_with("kimchi-dev/")) out.insert(id);
    return out;
}
bool is_local(const std::set<std::string> &ids, std::string_view provider) {
    const std::string id = lower(strip(provider));
    return ids.contains(id) || id.starts_with("entropy-local-") || id.starts_with("omarchy-local-");
}

}

struct Refresh::Part {
    std::mutex busy;
    const Options options;
    const Day day = today();
    Json seen = Json::object();                             // what was found the last time, and for which sums
    std::string seen_path;
    bool changed = false;

    std::string claude = claude_dir(), endpoint;
    std::optional<Codex> routes;
    std::unique_ptr<ClaudeStore> claude_store;
    std::unique_ptr<CodexStore> codex_store;
    std::unique_ptr<PiStore> pi_store;
    std::unique_ptr<OpencodeStore> opencode_store;
    std::unique_ptr<McodeStore> mcode_store;
    std::optional<std::set<std::string>> owners, pi, opencode;
    bool unreadable = false;

    explicit Part(Options how) : options(how), endpoint(claude_endpoint(claude_base_url(claude))) {
        (void)zone();
        if (const std::string root = own_cache(); !root.empty()) seen_path = under(root, "seen.json");
        if (!how.force && !seen_path.empty()) seen = read_object(seen_path);
        if (!seen["version"].is_string() || seen["version"].text != version) seen = Json::object();
        seen.set("version", std::string(version));
    }
    ~Part() { if (changed && !seen_path.empty()) (void)write_json(seen_path, dump(seen) + "\n"); }
    Part(const Part &) = delete;
    Part &operator=(const Part &) = delete;

    template <class T, class... A> static T &once(std::unique_ptr<T> &store, A &&...how) {
        if (!store) store = std::make_unique<T>(std::forward<A>(how)...);
        return *store;
    }
    ClaudeStore &of_claude() { return once(claude_store, claude, options.force); }
    CodexStore &of_codex() { return once(codex_store, options.force); }
    PiStore &of_pi() { return once(pi_store, options.force); }
    OpencodeStore &of_opencode() { return once(opencode_store); }
    McodeStore &of_mcode() { return once(mcode_store); }
    const Codex &codex_urls() { if (!routes) routes = codex_routes(); return *routes; }

    // What was kept under NAME, if the sum is still the same; else what MAKE makes. It is kept where it is complete.
    template <class Make> Json known(const std::string &name, std::uint64_t sum, Make make) {
        const std::string text = hex(sum);
        if (const Json &had = seen[name]; !options.force && had["sum"].is_string() && had["sum"].text == text) return had["value"];
        bool complete = true;
        Json value = make(complete);
        if (complete) {
            Json entry = Json::object();
            entry.set("sum", text);
            entry.set("value", value);
            seen.set(name, std::move(entry));
            changed = true;
        }
        return value;
    }

    Json claude_stats(bool &complete);
    Json codex_stats(bool &complete);
    Json opencode_stats(bool &complete);
    Json local_stats(bool &complete, const std::set<std::string> &ids);
    Json stats(std::string_view agent);
    void find_owners();
    std::set<std::string> found(const std::string &name, Store &store, const std::function<std::set<std::string>()> &make);
};

// ---- the four that this program counts itself -----------------------------------------------------------------------------------------
Json Refresh::Part::claude_stats(bool &complete) {
    Stats stats(day), shared(day);
    ClaudeStore &own = of_claude();
    Stats &others = own.any() ? stats : shared;
    own.rows([&](std::string_view owner, const Row &row) { if (owner == "claude") stats.add(row, row.model); }, day);
    of_pi().rows([](std::string_view provider, std::string_view, bool) { return provider == "anthropic"; }, [&](const Row &row) { others.add(row, row.model.empty() ? "claude" : row.model); }, day);
    of_opencode().rows([](std::string_view provider, std::string_view) { return provider == "anthropic"; },
                       [&](const Row &row) { const std::string name = last_part(row.model.empty() ? "claude" : row.model); others.add(row, name.empty() ? "claude" : name); }, day);
    complete = own.complete() && of_pi().complete() && of_opencode().complete();
    return own.any() ? stats.snapshot() : claude_fallback(claude, endpoint, day, shared);
}

Json Refresh::Part::codex_stats(bool &complete) {
    Stats stats(day);
    const auto name = [](std::string_view model) { return model.empty() ? std::string("codex") : std::string(model); };
    of_pi().rows([](std::string_view provider, std::string_view, bool codex) { return provider == "openai-codex" || codex; }, [&](const Row &row) { stats.add(row, name(row.model)); }, day);
    const Codex &urls = codex_urls();
    std::map<std::string, bool, std::less<>> ours;
    of_codex().rows([&](std::string_view provider, const Row &row) {
        if (!provider.empty() && provider != "openai") return;
        auto at = ours.find(row.model);
        if (at == ours.end()) at = ours.emplace(row.model, codex_route_owner("openai", row.model, urls) == "codex").first;
        if (at->second) stats.add(row, row.model);
    });
    of_opencode().rows([](std::string_view provider, std::string_view) { return provider == "openai"; }, [&](const Row &row) { stats.add(row, name(last_part(row.model))); }, day);
    complete = of_pi().complete() && of_codex().complete() && of_opencode().complete();
    return stats.snapshot();
}

Json Refresh::Part::opencode_stats(bool &complete) {
    Stats stats(day);
    const auto name = [](std::string_view model) {
        std::string last = last_part(model);
        last = last.substr(0, last.find(':'));
        if (last.empty()) return std::string("opencode");
        return lower(std::string_view(last).substr(0, 3)) == "glm" ? "GLM" + last.substr(3) : last;
    };
    const auto ours = [](std::string_view provider) { return provider == "opencode" || provider == "opencode-go"; };
    of_pi().rows([&](std::string_view provider, std::string_view, bool) { return ours(provider); }, [&](const Row &row) { stats.add(row, name(row.model)); }, day);
    of_opencode().rows([&](std::string_view provider, std::string_view) { return ours(provider); }, [&](const Row &row) { stats.add(row, name(row.model)); }, day);
    complete = of_pi().complete() && of_opencode().complete();
    return stats.snapshot();
}

Json Refresh::Part::local_stats(bool &complete, const std::set<std::string> &ids) {
    Stats stats(day);
    const auto add = [&](const Row &row) { const std::string_view name = strip(row.model); stats.add(row, name.empty() ? std::string_view("local") : name); };
    const Codex &urls = codex_urls();
    of_codex().rows([&](std::string_view provider, const Row &row) {
        const std::string owner = codex_route_owner(provider, row.model, urls);
        if ((owner == "local" || (owner.empty() && is_local(ids, provider) && !cloud_model(row.model))) && (row.prompts > 0 || row.tokens != Tokens{})) stats.add(row, row.model);
    });
    of_pi().rows([&](std::string_view provider, std::string_view model, bool codex) { return !codex && is_local(ids, provider) && !cloud_model(model); }, add, day);
    of_opencode().rows([&](std::string_view provider, std::string_view model) {
        return is_local(ids, provider) && !cloud_model(model) && !(lower(strip(provider)).starts_with("google") && model.starts_with("antigravity-"));
    }, add, day);
    of_claude().rows([&](std::string_view owner, const Row &row) { if (owner == "local") add(row); }, day);
    of_mcode().rows([&](std::string_view owner, const Row &row) { if (owner == "local") add(row); });
    complete = of_codex().complete() && of_pi().complete() && of_opencode().complete() && of_claude().complete() && of_mcode().complete();
    return stats.snapshot();
}

// The scripts' cached_scan, with their files: what one of them has just counted is not counted again, and the other way round.
Json Refresh::Part::stats(std::string_view agent) {
    List sources;
    Json match = Json::object();
    std::set<std::string> ids;
    const std::string projects = under(claude, "projects");
    if (agent == "claude") sources = {projects, claude}, match.set("claudeCodeEndpoint", endpoint);
    else if (agent == "codex") sources = {home(), usage::codex_home(), opencode_db()}, match.set("codexRoutes", codex_match(codex_urls()));
    else if (agent == "opencode") sources = {opencode_db()};
    else {
        ids = local_ids(codex_urls());
        sources = {"entropy", home(), usage::codex_home(), opencode_db(), projects};
        sources.insert(sources.end(), ids.begin(), ids.end());
        match.set("claudeCodeEndpoint", endpoint), match.set("codexRoutes", codex_match(codex_urls()));
    }
    for (auto &root : pi_roots()) sources.push_back(std::move(root));
    if (agent == "claude") sources.push_back(opencode_db());

    std::string identity;
    for (const auto &source : sources) (identity += identity.empty() ? "" : std::string(1, '\0')) += source;
    const std::string root = cache_root(), name = std::string(agent) + "-scan-" + sha1(identity).substr(0, 16), path = root.empty() ? "" : under(root, name + ".json");
    const auto recent = [&]() -> std::optional<Json> {
        if (options.age() <= 0 || path.empty()) return std::nullopt;
        const Json had = read_object(path);
        const Json &at = had["scannedAtMs"], &counted = had["stats"];
        if (had["schemaVersion"].num() != 2 || !had["scanDate"].is_string() || had["scanDate"].text != date(day) || at.type != Json::Number || !counted.is_object()) return std::nullopt;
        for (std::size_t i = 0; i < match.keys.size(); ++i) if (!(had[match.keys[i]] == match.items[i])) return std::nullopt;
        const double age = (static_cast<double>(now_ms()) - at.num()) / 1000;
        if (!(age >= 0 && age < options.age())) return std::nullopt;
        for (const char *key : {"todayPrompts", "todayTotalTokens", "recentDays", "activeDates", "modelUsage"}) if (!counted.find(key)) return std::nullopt;
        return normal(counted);
    };
    if (auto had = recent()) return *had;
    std::optional<QuietLock> lock;
    if (!root.empty()) lock.emplace(under(root, name + ".lock"));
    if (auto had = recent()) return *had;

    std::uint64_t sum = mix(static_cast<std::uint64_t>(day), quick(identity + dump(match)));
    for (Store *store : std::initializer_list<Store *>{&of_pi(), &of_opencode()}) sum = mix(store->sum(), sum);
    if (agent == "claude" || agent == "local") sum = mix(of_claude().sum(), sum);
    if (agent == "codex" || agent == "local") sum = mix(of_codex().sum(), sum);
    if (agent == "local") sum = mix(of_mcode().sum(), sum);
    // Without a transcript the numbers are Claude Code's own, from files that no sum here covers.
    if (agent == "claude" && !of_claude().any()) sum = mix(static_cast<std::uint64_t>(now_ms()), sum);
    bool whole = true;
    Json out = known(std::string(agent), sum, [&](bool &complete) {
        Json found_ = agent == "claude" ? claude_stats(complete) : agent == "codex" ? codex_stats(complete) : agent == "opencode" ? opencode_stats(complete) : local_stats(complete, ids);
        whole = complete;
        return found_;
    });
    if (whole && !path.empty()) {
        Json file = Json::object();
        file.set("schemaVersion", 2);
        file.set("scanDate", date(day));
        file.set("scannedAtMs", static_cast<long long>(now_ms()));
        for (std::size_t i = 0; i < match.keys.size(); ++i) file.set(match.keys[i], match.items[i]);
        file.set("stats", out);
        if (!write_json(path, dump(file) + "\n")) warn(agent, "could not write usage cache");
    }
    return out;
}

// ---- who else is there --------------------------------------------------------------------------------------------------------------
std::set<std::string> Refresh::Part::found(const std::string &name, Store &store, const std::function<std::set<std::string>()> &make) {
    const Json all = known(name, mix(store.sum(), 1), [&](bool &complete) {
        Json list = Json::array();
        for (const auto &one : make()) list.push(one);
        complete = store.complete();
        return list;
    });
    std::set<std::string> out;
    for (const Json &one : all.items) out.insert(one.text);
    return out;
}

void Refresh::Part::find_owners() {
    if (opencode) return;                                   // the last of the three: one that could not be read is asked again, or answered by the script
    // With --limits-only, and for twenty seconds, what was found last is good enough, as for the scripts.
    std::string places = claude + "\n" + endpoint + "\n" + usage::codex_home() + "\n" + opencode_db() + "\n" + dump(codex_match(codex_urls()));
    for (const auto &root : pi_roots()) places += "\n" + root;
    const std::string where = hex(mix(static_cast<std::uint64_t>(day), quick(places)));
    const auto list = [](const Json &from) { std::set<std::string> out; for (const Json &one : from.items) out.insert(one.text); return out; };
    if (const Json &had = seen["last"]; had["where"].is_string() && had["where"].text == where && had["at"].is_number()) {
        const double age = (static_cast<double>(now_ms()) - had["at"].num()) / 1000;
        if (age >= 0 && age < options.age()) { owners = list(had["owners"]), pi = list(had["pi"]), opencode = list(had["opencode"]); return; }
    }
    const Codex &urls = codex_urls();
    owners.emplace();
    const auto merge = [&](const std::set<std::string> &more) { owners->insert(more.begin(), more.end()); };
    merge(found("claude owners", of_claude(), [&] { std::set<std::string> out; of_claude().rows([&](std::string_view owner, const Row &) { out.emplace(owner); }, day); return out; }));
    merge(found("mcode owners", of_mcode(), [&] { std::set<std::string> out; of_mcode().rows([&](std::string_view owner, const Row &) { out.emplace(owner); }); return out; }));
    // The routes are no part of what lies there: the pairs are kept, and their owners looked up anew.
    for (const auto &pair : found("codex providers", of_codex(), [&] { std::set<std::string> out; of_codex().rows([&](std::string_view provider, const Row &row) { out.insert(std::string(provider) + "\n" + std::string(row.model)); }); return out; })) {
        const std::size_t cut = pair.find('\n');
        if (std::string owner = codex_route_owner(std::string_view(pair).substr(0, cut), std::string_view(pair).substr(cut + 1), urls); !owner.empty()) owners->insert(std::move(owner));
    }
    pi = found("pi providers", of_pi(), [&] { return of_pi().providers(); });
    opencode = found("opencode providers", of_opencode(), [&] { return of_opencode().providers(); });
    unreadable = !of_opencode().complete() || !of_pi().complete();
    if (unreadable || !of_claude().complete() || !of_codex().complete() || !of_mcode().complete()) return;
    const auto put = [](const std::set<std::string> &from) { Json out = Json::array(); for (const auto &one : from) out.push(one); return out; };
    Json last = Json::object();
    last.set("where", where);
    last.set("at", static_cast<long long>(now_ms()));
    last.set("owners", put(*owners)), last.set("pi", put(*pi)), last.set("opencode", put(*opencode));
    seen.set("last", std::move(last));
    changed = true;
}

Refresh::Refresh(Options how) : part(std::make_unique<Part>(how)), options(how), day(part->day) {}
Refresh::~Refresh() = default;
Json Refresh::stats(std::string_view agent) { const std::lock_guard hold(part->busy); return part->stats(agent); }
bool Refresh::routed(std::string_view agent) { const std::lock_guard hold(part->busy); part->find_owners(); return part->owners->contains(std::string(agent)); }
const std::set<std::string> &Refresh::pi() { const std::lock_guard hold(part->busy); part->find_owners(); return *part->pi; }
const std::set<std::string> &Refresh::opencode() { const std::lock_guard hold(part->busy); part->find_owners(); return *part->opencode; }
bool Refresh::doubt() { const std::lock_guard hold(part->busy); part->find_owners(); return part->unreadable; }

}
