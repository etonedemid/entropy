// Author: etonedemid
#include "usage.hpp"
#include <algorithm>

using namespace entropy;

namespace usage {

void note(std::string_view text) { (void)write_all(2, std::string(text) + "\n", "a note"); }
void warn(std::string_view agent, std::string_view text) { note("entropy-agent-usage-" + std::string(agent) + ": " + std::string(text)); }

// ---- places -----------------------------------------------------------------------------------------------------------------------
namespace {
std::string from(const char *name, std::string_view otherwise) {
    const std::string value = environment(name);
    return slashes(value.empty() ? under(home(), otherwise) : value);
}
std::string made(const std::string &path) { return make_folders(path) ? path : std::string(); }
}
std::string home() { return slashes(environment("HOME")); }
std::string under(const std::string &folder, std::string_view name) { return name.starts_with('/') ? slashes(name) : folder + (folder.ends_with('/') ? "" : "/") + std::string(name); }
std::string stripped(const char *name) { return std::string(strip(environment(name, 1U << 16U))); }
std::string config_home() { return from("XDG_CONFIG_HOME", ".config"); }
std::string data_home() { return from("XDG_DATA_HOME", ".local/share"); }
std::string state_home() { return from("XDG_STATE_HOME", ".local/state"); }
std::string agents_state() { return under(state_home(), "entropy/agents"); }
std::string cache_root() { return made(under(from("XDG_CACHE_HOME", ".cache"), "entropy/agent-usage")); }
std::string own_cache() { return made(under(from("XDG_CACHE_HOME", ".cache"), "entropy/usage")); }
std::string claude_dir() {
    const std::string given_ = environment("CLAUDE_CONFIG_DIR");
    return resolved(with_variables(expanded(given_.empty() ? "~/.claude" : given_)));
}
std::string codex_home() { return from("CODEX_HOME", ".codex"); }
std::string opencode_db() {
    const std::string root = under(data_home(), "opencode"), given_ = stripped("OPENCODE_DB");
    if (!given_.empty()) return under(root, slashes(expanded(given_)));
    const std::string normal = under(root, "opencode.db"), legacy = under(root, "opencode-v2.db");
    return !is_file(normal) && is_file(legacy) ? legacy : normal;
}
std::string omp_agent_dir() { return under(home(), ".omp/agent"); }
std::string pi_agent_dir() {
    const std::string given_ = stripped("PI_CODING_AGENT_DIR");
    return given_.empty() ? under(home(), ".pi/agent") : slashes(expanded(given_));
}
std::vector<std::string> pi_roots() {
    List folders;
    for (const char *name : {".pi", ".omp"}) {
        const std::string base = under(home(), name), all = under(base, "profiles");
        folders.push_back(under(base, "agent"));
        List profiles;
        for (const auto &entry : entries(all)) if (is_folder(under(all, entry.name))) profiles.push_back(entry.name);
        std::ranges::sort(profiles);                        // by the name alone: "work" is before "work-2", "work/agent" is not
        for (const auto &profile : profiles) folders.push_back(under(all, profile + "/agent"));
    }
    if (!stripped("PI_CODING_AGENT_DIR").empty()) folders.push_back(pi_agent_dir());
    List roots;
    for (const auto &folder : folders) roots.push_back(under(folder, "sessions"));
    for (const auto &folder : folders) {
        const Json settings = read_object(under(folder, "settings.json"));
        if (!settings["sessionDir"].is_string()) continue;
        const std::string root = expanded(strip(settings["sessionDir"].text));
        if (root.starts_with('/') && !root.contains('\0')) roots.push_back(root);
    }
    if (const std::string root = stripped("PI_CODING_AGENT_SESSION_DIR"); !root.empty()) roots.push_back(expanded(root));
    List real, out;
    for (const auto &root : roots) if (std::string path = resolved(root); !std::ranges::contains(real, path)) real.push_back(std::move(path));
    for (const auto &root : real)
        if (std::ranges::none_of(real, [&](const std::string &other) { return other != root && (other == "/" || root.starts_with(other + "/")); })) out.push_back(root);
    return out;
}
std::string search_path() {
    std::string out = environment("PATH", 1U << 16U);
    for (const char *more : {".local/bin", ".npm-global/bin", ".local/share/mise/shims"}) (out += out.empty() ? "" : ":") += under(home(), more);
    return out;
}
std::string find_command(const std::string &name) {
    const std::string path = search_path();
    for (std::string_view rest = path; !rest.empty();) {
        const std::string_view folder = rest.substr(0, rest.find(':'));
        rest.remove_prefix(std::min(rest.size(), folder.size() + 1));
        const std::string full = std::string(folder.empty() ? "." : folder) + "/" + name;
        if (exists(full) && !is_folder(full) && !::access(full.c_str(), X_OK)) return full;
    }
    return {};
}
Json read_object(const std::string &path) {
    const auto text = read_file(path);
    auto value = text ? Json::parse(*text) : std::nullopt;
    return value && value->is_object() ? std::move(*value) : Json::object();
}

// ---- counting ---------------------------------------------------------------------------------------------------------------------
std::uint64_t name_sum(std::string_view text) { return std::max<std::uint64_t>(1, quick(text)); }

Tokens tokens_of(const Json &usage) {
    const auto first = [&](std::string_view a, std::string_view b) { const Json *v = usage.find(a); if (!v) v = usage.find(b); return v ? token_count(*v) : 0; };
    return {first("input_tokens", "inputTokens"), first("output_tokens", "outputTokens"), first("cache_read_input_tokens", "cacheReadInputTokens"), first("cache_creation_input_tokens", "cacheCreationInputTokens")};
}

Stats::Stats(Day today_) : now(today_) { for (std::size_t i = 0; i < days.size(); ++i) days.at(i) = days_before(now, static_cast<int>(days.size() - 1 - i)); }

void Stats::add(const Row &row, std::string_view model) {
    const std::int64_t total = all_of(row.tokens);
    usage::add(prompts, row.prompts);
    if (row.session) sessions.insert(row.session);
    if (row.day != no_day) active.insert(row.day);
    if (total > 0) {
        auto at = std::ranges::find(models, model, &Model::name);
        if (at == models.end()) at = models.insert(at, {std::string(model), {}});
        usage::add(at->tokens, row.tokens);
        for (std::size_t i = 0; i < days.size(); ++i) if (days.at(i) == row.day) usage::add(recent.at(i), total);
    }
    if (row.day != now) return;
    usage::add(today_prompts, row.prompts);
    if (row.session) today_sessions.insert(row.session);
    usage::add(today_tokens, total);
    if (total <= 0) return;
    const auto at = std::ranges::find(today_models, model, &std::pair<std::string, std::int64_t>::first);
    if (at == today_models.end()) today_models.emplace_back(model, total);
    else usage::add(at->second, total);
}

namespace {
Json count(std::int64_t n) { return static_cast<long long>(n); }
Json days_of(const std::array<Day, 7> &days, const std::array<std::int64_t, 7> &counts) {
    Json out = Json::array();
    for (std::size_t i = 0; i < days.size(); ++i) {
        Json day = Json::object();
        day.set("date", date(days.at(i)));
        day.set("messageCount", count(counts.at(i)));
        out.push(std::move(day));
    }
    return out;
}
}

Json Stats::snapshot() const {
    Json out = Json::object(), by_model = Json::object(), dates = Json::array(), all = Json::object();
    for (const auto &[name, n] : today_models) by_model.set(name, count(n));
    for (Day day : active) dates.push(date(day));
    for (const Model &m : models) {
        Json bucket = Json::object();
        constexpr std::array<std::string_view, 4> fields{"inputTokens", "outputTokens", "cacheReadInputTokens", "cacheCreationInputTokens"};
        for (std::size_t k = 0; k < 4; ++k) bucket.set(fields.at(k), count(m.tokens.at(k)));
        all.set(m.name, std::move(bucket));
    }
    out.set("todayPrompts", count(today_prompts));
    out.set("todaySessions", count(static_cast<std::int64_t>(today_sessions.size())));
    out.set("todayTotalTokens", count(today_tokens));
    out.set("todayTokensByModel", std::move(by_model));
    out.set("recentDays", days_of(days, recent));
    out.set("totalPrompts", count(prompts));
    out.set("totalSessions", count(static_cast<std::int64_t>(sessions.size())));
    out.set("activeDays", count(static_cast<std::int64_t>(active.size())));
    out.set("activeDates", std::move(dates));
    out.set("modelUsage", std::move(all));
    return out;
}

Json base_record(std::string_view id, std::string_view name) {
    Json out = Json::object();
    out.set("schemaVersion", 1);
    out.set("id", std::string(id));
    out.set("name", std::string(name));
    out.set("updatedAt", iso_now());
    out.set("ready", false);
    out.set("hasLocalStats", false);
    out.set("hasPromptStats", true);
    out.set("tierLabel", "");
    out.set("usageStatusText", "");
    out.set("authHelpText", "");
    out.set("limits", Json::array());
    out.set("limitsStale", false);
    out.set("limitsFetchedAt", 0);
    const Json stats = Stats(today()).snapshot();
    for (std::size_t i = 0; i < stats.keys.size(); ++i) out.set(stats.keys[i], stats.items[i]);
    return out;
}

std::uint32_t Names::of(const std::string &name) {
    const auto [at, fresh] = numbers.try_emplace(name, static_cast<std::uint32_t>(all.size()));
    if (fresh) all.push_back(name);
    return at->second;
}

// ---- MiniMax Code -----------------------------------------------------------------------------------------------------------------
namespace {

std::string mcode_folder() {
    for (const char *name : {"MINIMAX_DATA_DIR", "MAVIS_DATA_DIR"}) if (const std::string value = stripped(name); !value.empty()) {
        std::error_code error;
        const auto whole = std::filesystem::absolute(expanded(value), error);
        return error ? slashes(value) : slashes(whole.lexically_normal().string());
    }
    return under(home(), ".minimax");
}

// The keys and texts of the part of YAML that these settings are written in.
Json yaml_blocks(std::string_view text) {
    struct Level { std::size_t indent; List path; };
    Json root = Json::object();
    std::vector<Level> stack;
    const auto bare = [](std::string_view s) {
        while (!s.empty() && (s.front() == '\'' || s.front() == '"')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == '\'' || s.back() == '"')) s.remove_suffix(1);
        return std::string(s);
    };
    for (std::string_view line : lines(text)) {
        while (!line.empty() && is_space(line.back())) line.remove_suffix(1);
        const std::size_t indent = std::min(line.find_first_not_of(' '), line.size());
        const std::string_view body = line.substr(indent);
        if (body.empty() || body.starts_with('#') || body.starts_with('-')) continue;
        const std::size_t colon = body.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view value = body.substr(colon + 1);
        if (!value.empty() && !value.starts_with(' ')) continue;
        while (!stack.empty() && stack.back().indent >= indent) stack.pop_back();
        if (stack.size() > 50) continue;
        const std::string key = bare(strip(body.substr(0, colon)));
        List path = stack.empty() ? List() : stack.back().path;
        Json *at = &root;
        for (const auto &part : path) if (Json *next = at->find(part)) at = next;
        value = strip(value.substr(0, value.find(" #")));
        if (at->keys.size() > 1000) continue;
        if (!value.empty()) { at->set(key, bare(value)); continue; }
        at->set(key, Json::object());
        path.push_back(key);
        stack.push_back({indent, std::move(path)});
    }
    return root;
}

constexpr std::array usage_keys = std::to_array<Want>({{"input"}, {"output"}, {"cacheRead"}, {"cacheWrite"}, {"totalTokens"}});
constexpr std::array message_keys = std::to_array<Want>({{"role"}, {"provider"}, {"model"}, {"timestamp"}, {"usage", usage_keys}});
constexpr std::array entry_keys = std::to_array<Want>({{"model"}, {"timestamp"}, {"message", message_keys}});

}

McodeStore::McodeStore() {
    const std::string folder = mcode_folder();
    root = under(folder, "v2/sessions");
    if (!is_folder(root)) return;
    for (auto &path : files_under(root, [](const Entry &e) { return e.type != DT_DIR && e.name == "messages.jsonl"; }, &whole)) files.push_back(look_at(std::move(path)));
    std::ranges::sort(files, {}, &Found::path);
    const Json settings = yaml_blocks(clean(text_of(under(folder, "config.yaml"))));
    const Json &providers = settings["custom_provider"];
    for (std::size_t i = 0; providers.is_object() && i < providers.items.size(); ++i) {
        const Json &url = providers.items[i]["options"]["baseURL"];
        routes[providers.keys[i]] = url.is_string() ? endpoint_owner(url.text) : "";
    }
}
std::uint64_t McodeStore::sum() {
    std::uint64_t all = quick(zone(), sum_of(files));
    for (const auto &[name, owner] : routes) all = quick(name + "\n" + owner, all);
    return all;
}
void McodeStore::rows(const std::function<void(std::string_view, const Row &)> &take) {
    for (const Found &file : files) {
        const std::uint64_t session = name_sum("mcode:" + std::string(folder_of(file.path)));
        std::vector<Day> pending;
        std::string route = "minimax";
        const auto fd = open_file(file.path);
        if (!fd) { whole = false; continue; }
        Feed feed(*fd, 0);
        for (Line line; feed.next(line);) {
            const auto entry = pick(line.text, entry_keys);
            if (!entry || !(*entry)["message"].is_object()) continue;
            const Json &message = (*entry)["message"], &usage = message["usage"];
            Day day = no_day;
            for (const Json *when : {&message["timestamp"], &(*entry)["timestamp"]}) if (day == no_day && when->type != Json::Null) day = local_day(when);
            if (day == no_day) continue;
            const Json &role = message["role"];
            if (!role.is_string()) continue;
            if (role.text == "user") { pending.push_back(day); continue; }
            if (role.text != "assistant") continue;
            const Json &named = either(message["model"], (*entry)["model"]);
            std::string model(strip(given(named) ? str(named) : "minimax"));
            if (model.empty()) model = "minimax";
            const std::string provider = message["provider"].type == Json::Null ? "" : str(message["provider"]);
            if (provider.empty() || provider == "minimax" || provider == "minimax_api" || provider == "minimax_oauth") route = "minimax";
            else {
                constexpr std::string_view custom = "custom_provider:";
                const auto at = provider.starts_with(custom) ? routes.find(provider.substr(custom.size())) : routes.end();
                route = at == routes.end() ? "" : at->second == "local" && cloud_model(model) ? "ollama" : at->second;
            }
            if (!route.empty()) for (Day asked : pending) take(route, {asked, session, model, {}, 1});
            pending.clear();
            if (route.empty() || !usage.is_object()) continue;
            Tokens tokens{token_count(usage["input"]), token_count(usage["output"]), token_count(usage["cacheRead"]), token_count(usage["cacheWrite"])};
            if (!tokens[0] && !tokens[1]) tokens[0] = std::max<std::int64_t>(0, token_count(usage["totalTokens"]) - tokens[2] - tokens[3]);
            if (tokens != Tokens{}) take(route, {day, session, model, tokens, 0});
        }
        if (feed.error()) whole = false;
        if (!route.empty()) for (Day asked : pending) take(route, {asked, session, "", {}, 1});
    }
}

}
