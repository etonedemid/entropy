// Author: etonedemid
// Claude: the record of entropy-agent-usage-claude. The sign-in is Claude Code's own, which alone renews it.
#include "usage.hpp"
#include <algorithm>
#include <sys/file.h>

using namespace entropy;

namespace usage {
namespace {

const std::set<std::string_view> local_commands{"add-dir", "advisor", "agents", "allowed-tools", "android", "app", "artifacts", "autocompact", "autofix-pr", "auto-mode-setup", "background", "bashes", "bg", "branch",
    "break-reminder", "breaks", "brief", "btw", "bug", "cd", "checkpoint", "clear", "cloud-plugins", "color", "compact", "config", "context", "copy", "cost", "daemon", "design-consent", "design-login", "design-revoke",
    "desktop", "diff", "downtime", "effort", "exit", "export", "extra-usage", "fast", "feedback", "focus", "fork", "goal", "heapdump", "help", "hooks", "ide", "import", "install", "install-github-app", "install-slack-app",
    "ios", "list-agents", "login", "logout", "loops", "marketplace", "mcp", "memory", "memory-pause", "mobile", "model", "name", "new", "output-style", "passes", "pause-memory", "peers", "permissions", "plan", "plugin",
    "plugins", "powerup", "privacy-settings", "pro-trial-expired", "quit", "radio", "rate-limit-options", "rc", "recap", "reload-plugins", "reload-skills", "remote", "remote-control", "remote-env", "rename", "reset",
    "restart", "resume", "rewind", "scroll-speed", "session", "settings", "setup-bedrock", "setup-vertex", "skill-doctor", "skills", "stats", "status", "stickers", "stop", "subtask", "tasks", "teleport", "terminal-setup",
    "theme", "toggle-memory", "tp", "tui", "ultraplan", "ultrareview", "undo", "update", "upgrade", "usage", "usage-credits", "version", "voice", "web-setup", "wellbeing", "workflow-launch-exec", "workflows"};

std::string text_or(const Json &value) { return value.truthy() ? str(value) : std::string(); }
Json whole(std::int64_t n) { return static_cast<long long>(n); }

bool typed(const Json &display) {
    const std::string text = text_or(display);
    const std::string_view all = strip(text);
    if (!all.starts_with('/')) return true;
    const std::string_view name = strip_left(all.substr(1));
    std::size_t end = 0;
    while (end < name.size() && strip_left(name.substr(end)).size() == name.size() - end) ++end;       // a space can be of several bytes
    return !local_commands.contains(lower(name.substr(0, end)));
}

// The prompts of today and their sessions, from the list that Claude Code keeps of what was typed.
std::pair<std::int64_t, std::int64_t> from_history(const std::string &folder, std::string_view endpoint, Day day) {
    if (claude_owner(nullptr, endpoint) != "claude") return {0, 0};
    static constexpr std::array keys = std::to_array<Want>({{"timestamp"}, {"display", {}, 4096}, {"sessionId"}});
    const auto fd = open_file(under(folder, "history.jsonl"));
    if (!fd) return {0, 0};
    // Only what follows the last line of another day counts.
    std::int64_t prompts = 0;
    std::set<std::string> sessions;
    Feed feed(*fd, 0);
    for (Line line; feed.next(line);) for (std::string_view rest = line.text; !rest.empty();) {     // a lone \r ends a line too, for them
        const std::string_view one = rest.substr(0, rest.find('\r'));
        rest.remove_prefix(std::min(rest.size(), one.size() + 1));
        const auto entry = pick(strip(one), keys);
        if (!entry || !entry->is_object()) continue;
        const std::int64_t at = number((*entry)["timestamp"]);
        const Day of = day_at(at / 1000);
        // A time that is no day is one before all, or after all of them.
        if (of == no_day ? at < now_ms() : of < day) { prompts = 0; sessions.clear(); continue; }
        if (!typed((*entry)["display"])) continue;
        ++prompts;
        if ((*entry)["sessionId"].truthy()) sessions.insert(str((*entry)["sessionId"]));
    }
    return {prompts, static_cast<std::int64_t>(sessions.size())};
}

}

Json claude_fallback(const std::string &folder, std::string_view endpoint, Day day, const Stats &shared) {
    Json out = Stats(day).snapshot();
    const auto here = [&](const std::string *model) { return claude_owner(model, endpoint) == "claude"; };
    const auto [today_prompts, today_sessions] = from_history(folder, endpoint, day);
    const auto text = read_file(under(folder, "stats-cache.json"));
    const auto kept = text ? Json::parse(*text) : std::nullopt;
    if (kept && kept->is_object()) {
        const auto entries_of = [&](std::string_view key) { std::vector<const Json *> all; if ((*kept)[key].type == Json::Array) for (const Json &e : (*kept)[key].items) if (e.is_object()) all.push_back(&e); return all; };
        std::map<std::string, Json> by_day;
        for (const Json *entry : entries_of("dailyModelTokens")) {
            const Json &date_ = (*entry)["date"], &models = (*entry)["tokensByModel"];
            if (!date_.is_string() || by_day.contains(date_.text)) continue;
            Json &tokens = by_day[date_.text] = Json::object();
            for (std::size_t i = 0; models.is_object() && i < models.items.size(); ++i) if (const std::int64_t n = number(models.items[i]); n > 0 && here(&models.keys[i])) tokens.set(models.keys[i], whole(n));
        }
        const auto total = [&](const std::string &d) { std::int64_t n = 0; if (const auto at = by_day.find(d); at != by_day.end()) for (const Json &t : at->second.items) add(n, number(t)); return n; };
        Json recent = Json::array(), usage = Json::object(), dates = Json::array();
        for (int i = 6; i >= 0; --i) {
            Json one = Json::object();
            const std::string d = date(days_before(day, i));
            one.set("date", d);
            one.set("messageCount", whole(total(d)));
            recent.push(std::move(one));
        }
        const Json &models = (*kept)["modelUsage"];
        for (std::size_t i = 0; models.is_object() && i < models.items.size(); ++i) {
            if (!models.items[i].is_object() || !here(&models.keys[i])) continue;
            Json bucket = Json::object();
            for (const char *field : {"inputTokens", "outputTokens", "cacheReadInputTokens", "cacheCreationInputTokens"}) bucket.set(field, whole(number(models.items[i][field])));
            usage.set(models.keys[i], std::move(bucket));
        }
        const bool ours = here(nullptr);
        std::set<std::string> active;
        if (ours) for (const Json *entry : entries_of("dailyActivity")) if (number((*entry)["messageCount"]) > 0 && (*entry)["date"].truthy()) active.insert(str((*entry)["date"]));
        for (const auto &d : active) dates.push(d);
        out.set("todayPrompts", whole(today_prompts));
        out.set("todaySessions", whole(today_sessions));
        out.set("todayTotalTokens", whole(total(date(day))));
        out.set("todayTokensByModel", by_day.contains(date(day)) ? by_day[date(day)] : Json::object());
        out.set("recentDays", std::move(recent));
        out.set("modelUsage", std::move(usage));
        out.set("totalPrompts", whole(ours ? number((*kept)["totalMessages"]) : 0));
        out.set("totalSessions", whole(ours ? number((*kept)["totalSessions"]) : 0));
        out.set("activeDays", whole(static_cast<std::int64_t>(active.size())));
        out.set("activeDates", std::move(dates));
    } else if (today_prompts || today_sessions) out.set("todayPrompts", whole(today_prompts)), out.set("todaySessions", whole(today_sessions));
    if (shared.total_prompts() <= 0) return out;

    // And what other programs did with the same account.
    const Json more = shared.snapshot();
    for (const char *key : {"todayPrompts", "todaySessions", "todayTotalTokens", "totalPrompts", "totalSessions"}) out.set(key, whole(number(out[key]) + number(more[key])));
    const auto add = [](Json &into, const Json &from) { for (std::size_t i = 0; i < from.items.size(); ++i) into.set(from.keys[i], whole(number(into[from.keys[i]]) + number(from.items[i]))); };
    add(*out.find("todayTokensByModel"), more["todayTokensByModel"]);
    Json &usage = *out.find("modelUsage");
    for (std::size_t i = 0; i < more["modelUsage"].items.size(); ++i) {
        const std::string &model = more["modelUsage"].keys[i];
        if (!usage.find(model)) usage.set(model, more["modelUsage"].items[i]);
        else add(*usage.find(model), more["modelUsage"].items[i]);
    }
    for (std::size_t i = 0; i < 7; ++i) { Json &one = out.find("recentDays")->items.at(i); one.set("messageCount", whole(number(one["messageCount"]) + number(more["recentDays"].items.at(i)["messageCount"]))); }
    std::set<std::string> dates;
    for (const Json *from : {&std::as_const(out)["activeDates"], &more["activeDates"]}) for (const Json &d : from->items) dates.insert(str(d));
    Json all = Json::array();
    for (const auto &d : dates) all.push(d);
    out.set("activeDays", whole(std::max({static_cast<std::int64_t>(dates.size()), number(out["activeDays"]), number(more["activeDays"])})));
    out.set("activeDates", std::move(all));
    return out;
}

namespace {

// ---- the sign-in --------------------------------------------------------------------------------------------------------------------
struct Login { std::string token, plan, identity, email; double expires = 0, refresh_expires = 0; };

std::string profile_path(const std::string &folder) {
    const std::string legacy = under(folder, ".config.json"), configured = environment("CLAUDE_CONFIG_DIR");
    if (exists(legacy)) return legacy;
    if (folder == resolved(expanded("~/.claude")) && !(!configured.empty() && resolved(with_variables(expanded(configured))) == folder)) return under(home(), ".claude.json");
    return under(folder, ".claude.json");
}
// "5x" of "default_claude_max_5x"
std::string size_in(std::string_view tier) {
    const std::string small = lower(tier);
    for (std::size_t at = small.find("max_"); at != std::string::npos; at = small.find("max_", at + 1)) {
        std::size_t end = at + 4;
        while (end < small.size() && is_digit(small[end])) ++end;
        if (end > at + 4 && end < small.size() && small[end] == 'x') return std::string(tier.substr(at + 4, end - at - 3));
    }
    return {};
}
Login login_in(const std::string &folder) {
    Login out;
    const Json profile = read_object(profile_path(folder));
    const Json &account = profile["oauthAccount"];
    out.identity = text_or(account["accountUuid"]);
    out.email = text_or(account["emailAddress"]);
    const Json file = read_object(under(folder, ".credentials.json"));
    const Json &login = file["claudeAiOauth"];
    if (!login.is_object()) return out;
    std::string tier = text_or(account["userRateLimitTier"]);
    if (tier.empty()) tier = text_or(account["organizationRateLimitTier"]);
    std::string size = size_in(tier);
    if (size.empty()) size = size_in(text_or(login["rateLimitTier"]));
    std::string plan = text_or(login["subscriptionType"]);
    if (!plan.empty()) plan.front() = to_upper(plan.front());
    out.plan = size.empty() ? plan : (plan.empty() ? "Max" : plan) + " " + size;
    out.token = text_or(login["accessToken"]);
    out.expires = static_cast<double>(number(login["expiresAt"]));
    out.refresh_expires = static_cast<double>(number(login["refreshTokenExpiresAt"]));
    return out;
}

// ---- the limits ---------------------------------------------------------------------------------------------------------------------
double share(const Json &value) {
    if (value.type == Json::Null || value.type == Json::Bool) return -1;
    std::string text = str(value);
    replace_all(text, "%", "");
    const double n = float_of(text).value_or(-1);
    return n >= 0 ? std::min(1.0, n / 100.0) : -1;
}
std::string reset_at(const Json &value) {
    const std::string raw(strip(value.type == Json::Null ? "" : str(value)));
    if (raw.empty()) return {};
    if (space_free_digits(raw, 18)) {
        const double at = static_cast<double>(entropy::number<std::int64_t>(raw).value_or(0));
        return iso_utc(at < 1e12 ? at : at / 1000).value_or(raw);
    }
    std::string text = raw;
    replace_all(text, "Z", "+00:00");
    const auto time = from_iso(text);
    return time ? iso(*time) : raw;
}
void put(Json &limits, const std::string &label, double percent, const Json &resets, bool titled) {
    Json one = Json::object();
    one.set("label", label);
    if (titled) one.set("title", label);
    one.set("percent", real(percent));
    one.set("resetsAt", reset_at(resets));
    limits.push(std::move(one));
}

struct Probe { Json limits; std::string help; bool ok = false, limited = false, refused = false, transport = false; };
Probe probe(const std::string &token) {
    constexpr std::string_view still = " Local Claude Code stats are still shown.";
    // The scripts' library names itself by the version of Python.
    std::string python = link_text("/usr/bin/python3");
    python = std::string(base_name(python)).substr(std::min<std::size_t>(6, base_name(python).size()));
    const Answered got = ask("https://api.anthropic.com/api/oauth/usage", {{"Authorization", "Bearer " + token}, {"Anthropic-Beta", "oauth-2025-04-20"}, {"Accept", "application/json"}, {"User-Agent", "Python-urllib/" + (python.empty() ? "3" : python)}});
    Probe out;
    if (got.status == 429) {
        out.limited = true;
        out.help = "Anthropic's usage endpoint is rate limiting checks right now" + (got.retry_after.empty() ? "" : " (retry after " + got.retry_after + "s)") + "." + std::string(still);
    } else if (got.status == 401 || got.status == 403) {
        out.refused = true;
        out.help = "Anthropic refused Claude Code's sign-in. Start Claude Code, or run `claude auth login`, to sign in again.";
    } else if (got.status) out.help = "Anthropic's usage endpoint returned status " + std::to_string(got.status) + "." + std::string(still);
    else if (got.transport) out.transport = true, out.help = "Couldn't reach Anthropic's usage endpoint. Retrying shortly." + std::string(still);
    else if (!got.body) out.help = "Anthropic's usage endpoint returned an invalid answer." + std::string(still);
    if (!got.body) return out;

    const Json &all = *got.body;
    out.limits = Json::array();
    for (const auto &[key, label] : {std::pair("five_hour", "Session (5-hour)"), std::pair("seven_day", "Weekly (7-day)")})
        if (all[key].is_object()) if (const double percent = share(all[key]["utilization"]); percent >= 0) put(out.limits, label, percent, all[key]["resets_at"], false);
    std::set<std::pair<std::string, std::string>> seen;
    if (all["limits"].type == Json::Array)
        for (const Json &entry : all["limits"].items) {
            const Json &model = entry["scope"]["model"];
            if (!model.is_object()) continue;
            const std::string named = text_or(model["display_name"].truthy() ? model["display_name"] : model["id"]), how = text_or(entry["kind"]);
            const std::string name(strip(named)), kind(strip(how));
            if (name.empty() || seen.contains({name, kind})) continue;
            const double percent = share(entry["percent"]);
            if (percent < 0) continue;
            seen.emplace(name, kind);
            const std::string small = lower(kind);
            const std::string window = small.contains("month") ? "Monthly" : small.contains("week") || small.contains("day") ? "Weekly" : small.contains("hour") || small.contains("session") ? "Session" : "";
            put(out.limits, window.empty() ? name : name + " " + window, percent, entry["resets_at"], true);
        }
    out.ok = !out.limits.items.empty();
    if (!out.ok) out.help = "Anthropic's usage endpoint returned no limits." + std::string(still);
    return out;
}

Limits limits_of(const Login &login, bool force, const std::string &cache_name) {
    Limits out;
    out.help = "Run `claude auth login` to restore authoritative usage.";
    const std::string root = cache_root();
    LimitsCache cache(root.empty() ? "" : under(root, cache_name));
    const bool had = !cache.limits.items.empty();
    out.fetched_at = had ? cache.fetched_at : 0;
    if (login.token.empty()) { out.limits = cache.limits, out.status = "Waiting for auth"; return out; }
    const auto now = static_cast<double>(now_ms());
    const std::string last = had ? " — showing the last known limits." : ".";
    if (login.expires > 0 && login.expires <= now) {
        out.limits = cache.limits;
        if (login.refresh_expires > now) out.status = "Limits paused", out.help = "Claude Code's access token has lapsed" + last + " Start Claude Code to refresh it; signing in again is not needed.";
        else out.status = "Sign-in expired", out.help = "Claude Code's saved sign-in expired" + last + " Start Claude Code, or run `claude auth login`, to refresh it.";
        return out;
    }
    if (cache.fresh(force)) { out.limits = cache.limits, out.live = true, out.help.clear(); return out; }
    Probe got = probe(login.token);
    if (got.ok) { out.fetched_at = cache.save("claude", got.limits, false); out.limits = std::move(got.limits), out.live = true, out.help.clear(); return out; }
    out.retry = got.transport;
    out.help = got.help;
    if (had) out.limits = cache.limits, out.live = got.limited && cache.younger_than(900);
    else out.status = "Claude limits unavailable";
    if (got.refused) out.status = "Sign-in expired";
    return out;
}
std::string name_only(std::string_view text) {
    std::string out;
    for (char c : text) if (is_word(c) || c == '-') out += c;
    return out;
}

// The scripts hold this while they change who is signed in.
Fd accounts_held() {
    const std::string root = under(agents_state(), "accounts");
    if (!is_folder(root)) return {};
    Fd fd(open_raw(AT_FDCWD, under(root, ".claude.lock"), O_WRONLY | O_CREAT | O_APPEND));
    if (fd) while (::flock(fd.get(), LOCK_SH) && errno == EINTR) {}
    return fd;
}

}

std::optional<std::string> claude_record(Refresh &refresh) {
    const std::string folder = claude_dir();
    const Json stats = refresh.stats("claude");
    const bool force = refresh.options.force;
    std::vector<Account> registered;
    std::vector<Login> logins;
    {
        const Fd held = accounts_held();
        registered = registered_accounts("claude");
        for (const Account &a : registered) {
            const Json &where = a.entry["login"].truthy() ? a.entry["login"] : a.entry["home"];
            logins.push_back(login_in(resolved(where.truthy() ? with_variables(expanded(str(where))) : expanded("~/.claude"))));
        }
    }
    Json accounts = Json::array(), record = base_record("claude", "Claude");
    Limits limits;
    std::string plan, account_name;
    bool chosen = false;
    for (std::size_t i = 0; i < registered.size(); ++i) {
        const Account &a = registered[i];
        const Login &login = logins[i];
        std::string key = name_only(login.identity.empty() ? text_or(a.entry["accountId"]) : login.identity);
        if (key.empty()) key = str(a.entry["id"]);
        // The scripts' name for it, which a stranger's id could lead out of the folder.
        if (key.contains('/')) key = name_only(key);
        const Limits got = limits_of(login, force, a.entry["primary"].truthy() && login.identity.empty() ? "claude-limits.json" : "claude-limits-" + key + ".json");
        Json entry = account_entry(a, got, login.plan);
        if (!login.email.empty()) entry.set("email", login.email);
        if (a.active && !chosen) chosen = true, limits = got, plan = entry["plan"].text, account_name = entry["email"].text, limits.stale = entry["stale"].flag;
        accounts.push(std::move(entry));
    }
    if (!chosen) {
        const Login login = login_in(folder);
        const std::string key = name_only(login.identity);
        limits = limits_of(login, force, key.empty() ? "claude-limits.json" : "claude-limits-" + key + ".json");
        limits.stale = !limits.live && !limits.limits.items.empty();
        plan = login.plan;
        const bool in_use = exists(folder) || exists(profile_path(folder)) || number(stats["totalPrompts"]) > 0 || stats["modelUsage"].truthy() || number(stats["todayPrompts"]) > 0 || !limits.limits.items.empty();
        if (in_use) account_name = login.email;
        else limits = {};
    }
    record.set("ready", number(stats["totalPrompts"]) > 0 || stats["modelUsage"].truthy() || !limits.limits.items.empty());
    record.set("hasLocalStats", true);
    record.set("tierLabel", plan);
    record.set("usageStatusText", limits.status);
    record.set("authHelpText", limits.help);
    record.set("limits", limits.limits);
    record.set("limitsStale", limits.stale);
    record.set("limitsFetchedAt", whole(limits.fetched_at));
    if (!account_name.empty()) record.set("accountName", account_name);
    if (limits.retry) record.set("retryAdvised", true);
    if (!registered.empty()) {
        Json how = Json::object();
        how.set("threshold", whole(registered.front().threshold));
        record.set("accountSwitch", std::move(how));
        record.set("accounts", std::move(accounts));
    }
    for (std::size_t i = 0; i < stats.keys.size(); ++i) record.set(stats.keys[i], stats.items[i]);
    return sorted_dump(normal(record));
}

}
