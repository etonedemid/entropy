// Author: etonedemid
// opencode and the models of this computer: the records of entropy-agent-usage-opencode and -local.
#include "usage.hpp"
#include <algorithm>

using namespace entropy;

namespace usage {
namespace {

std::string text_or(const Json &value) { return value.truthy() ? str(value) : std::string(); }

std::string key_in(const std::string &path) {
    const Json all = read_object(path);
    for (const char *name : {"opencode", "opencode-go"}) {
        const Json *entry = all.find(name);
        if (entry && entry->is_object()) entry = entry->find("key");
        if (!entry || !entry->is_string()) continue;
        const std::string_view key = strip(entry->text);
        if (!key.empty() && !key.starts_with('!') && !key.starts_with('$')) return std::string(key);
    }
    return {};
}
std::vector<Credential> candidates() {
    std::vector<Credential> all, out;
    std::optional<Credential> console;
    for (const char *name : {"OPENCODE_API_KEY", "OPENCODE_GO_API_KEY"}) all.push_back({stripped(name), "", false, 0});
    for (Credential &c : opencode_credentials()) if (c.console) console = std::move(c); else all.push_back(std::move(c));
    for (const std::string &path : {under(data_home(), "opencode/auth.json"), under(pi_agent_dir(), "auth.json"), under(omp_agent_dir(), "auth.json")}) all.push_back({key_in(path), "", false, 0});
    for (Credential &c : all) if (!c.token.empty() && !std::ranges::contains(out, c.token, &Credential::token)) out.push_back(std::move(c));
    if (console) out.push_back(std::move(*console));
    return out;
}

Json windows_of(const Json &answer) {
    Json out = Json::array();
    const Json &usage = answer["usage"].is_object() ? answer["usage"] : answer;
    for (const auto &[name, label] : {std::pair("rolling", "Rolling (5h)"), std::pair("weekly", "Weekly (7-day)"), std::pair("monthly", "Monthly")}) {
        const Json &window = usage[name].is_object() ? usage[name] : answer[std::string(name) + "Usage"];
        if (!window.is_object()) continue;
        const Json &said = window.find("percent") ? window["percent"] : window["usagePercent"];
        const auto n = said.type == Json::Number ? std::optional(said.num()) : said.is_string() ? float_of(said.text) : std::nullopt;
        if (!n || !std::isfinite(*n) || *n < 0) continue;
        const double percent = text_or(window["status"]) == "rate-limited" ? 1.0 : std::min(1.0, *n / 100.0);
        std::string resets;
        if (window["resetsAt"].is_string()) {
            const std::string_view raw = strip(window["resetsAt"].text);
            std::string text(raw);
            replace_all(text, "Z", "+00:00");
            if (from_iso(text)) resets = raw;
        }
        if (const std::int64_t s = number(window["resetInSec"]); resets.empty() && s > 0) resets = iso_now(s);
        Json one = Json::object();
        one.set("label", label);
        one.set("percent", real(percent));
        one.set("resetsAt", resets);
        out.push(std::move(one));
    }
    return out;
}

struct Zen { Limits limits; bool signed_in = false; };
Zen limits_of(bool force) {
    constexpr std::string_view still = " Local OpenCode stats are still shown.";
    Zen out;
    const auto all = candidates();
    out.signed_in = !all.empty();
    const auto answer = [&](const Json &limits, std::int64_t at, bool stale) {
        const bool any = !limits.items.empty();
        out.limits.limits = limits, out.limits.tier = any ? "Go" : "", out.limits.stale = stale && any, out.limits.fetched_at = any ? at : 0;
    };
    struct Refused { std::string help; Json limits; std::int64_t at; bool expired; };
    std::optional<Refused> refused;
    bool no_plan = false;
    for (const Credential &c : all) {
        LimitsCache cache(LimitsCache::named("opencode", c.token));
        const Json before = cache.limits;
        const std::int64_t at = cache.fetched_at;
        if (cache.data["noPlan"].type == Json::Bool && cache.data["noPlan"].flag && !force && cache.younger_than(3600)) { no_plan = true; continue; }
        if (cache.fresh(force)) { answer(before, at, false); return out; }
        std::vector<std::pair<std::string, std::string>> headers{{"Authorization", "Bearer " + c.token}, {"Accept", "application/json"}, {"User-Agent", "entropy-agent-usage-opencode/1.0"}};
        if (!c.org.empty()) headers.emplace_back("X-Opencode-Org-Id", c.org);
        const Answered got = ask(c.console ? "https://opencode.ai/inference/go/v1/usage" : "https://opencode.ai/zen/go/v1/usage", headers);
        std::string help;
        if (got.status == 401) {
            const bool expired = (c.console && c.expires > 0 && c.expires <= static_cast<double>(now_ms())) || (refused && refused->expired);
            if (!refused || (refused->limits.items.empty() && !before.items.empty()))
                refused = {"OpenCode rejected the saved key. Reconnect OpenCode Go with /connect in the TUI, or set OPENCODE_API_KEY.", before, at, expired};
            else refused->expired = expired;
            continue;
        }
        if (got.status == 403) { cache.save("opencode", Json::array(), true, {{"noPlan", true}}); no_plan = true; continue; }
        if (got.transport) help = "Couldn't reach OpenCode's usage endpoint. Retrying shortly." + std::string(still);
        else if (got.status) help = "OpenCode's usage endpoint returned status " + std::to_string(got.status) + "." + std::string(still);
        else if (!got.body || !got.body->is_object() || got.body->items.empty()) help = "OpenCode's usage endpoint returned no data." + std::string(still);
        else {
            const Json limits = windows_of(*got.body);
            if (!limits.items.empty()) { answer(limits, cache.save("opencode", limits, true), false); return out; }
            help = "OpenCode's usage endpoint returned no quota windows." + std::string(still);
        }
        out.limits.retry = got.transport;
        answer(before, at, true);
        if (!before.items.empty()) out.limits.help = help;
        else if (!no_plan) out.limits.status = "OpenCode limits unavailable", out.limits.help = help;
        return out;
    }
    if (no_plan || !refused) return out;
    answer(refused->limits, refused->at, true);
    out.limits.status = "Sign-in expired";
    out.limits.help = refused->expired ? "OpenCode's Console session has expired. Run `opencode auth login` to refresh it." : refused->help;
    return out;
}

}

std::optional<std::string> opencode_record(Refresh &refresh) {
    const Json stats = refresh.stats("opencode");
    const Zen zen = limits_of(refresh.options.force);
    Json record = base_record("opencode", "OpenCode");
    record.set("ready", number(stats["totalPrompts"]) > 0 || !zen.limits.limits.items.empty() || zen.signed_in);
    record.set("hasLocalStats", number(stats["totalSessions"]) > 0 || number(stats["totalPrompts"]) > 0 || stats["modelUsage"].truthy());
    record.set("tierLabel", zen.limits.tier);
    record.set("usageStatusText", zen.limits.status);
    record.set("authHelpText", zen.limits.help);
    record.set("limits", zen.limits.limits);
    record.set("limitsStale", zen.limits.stale);
    record.set("limitsFetchedAt", static_cast<long long>(zen.limits.fetched_at));
    for (std::size_t i = 0; i < stats.keys.size(); ++i) record.set(stats.keys[i], stats.items[i]);
    if (zen.limits.retry) record.set("retryAdvised", true);
    return dump(normal(record));
}

std::optional<std::string> local_record(Refresh &refresh) {
    if (harness_there()) return std::nullopt;               // their sessions can be with local models too, and only the script reads those
    const Json stats = refresh.stats("local");
    const bool in_use = number(stats["totalSessions"]) > 0;
    Json record = base_record("local", "Local models");
    record.set("ready", in_use);
    record.set("hasLocalStats", in_use);
    for (std::size_t i = 0; i < stats.keys.size(); ++i) record.set(stats.keys[i], stats.items[i]);
    return sorted_dump(normal(record));
}

}
