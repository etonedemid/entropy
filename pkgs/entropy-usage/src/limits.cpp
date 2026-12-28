// Author: etonedemid
// What the providers said last about their limits. The files are the scripts' own, so that neither they nor this program asks more
// often than one of them alone would.
#include "usage.hpp"
#include <algorithm>
#include <cmath>
#include <sys/file.h>

using namespace entropy;

namespace usage {
namespace {

std::int64_t stamp(const Json &value) {
    if (value.type != Json::Number) return 0;
    const double v = value.num();
    return std::isfinite(v) && v > 0 && v < 9e18 ? static_cast<std::int64_t>(v) : 0;
}
std::string text_or(const Json &value) { return value.truthy() ? str(value) : std::string(); }

Json still_open(const Json &entries) {
    Json out = Json::array();
    if (entries.type != Json::Array) return out;
    for (const Json &entry : entries.items) {
        if (!entry.is_object()) continue;
        Json kept = normal(entry);
        std::string until = text_or(entry["resetsAt"]);
        replace_all(until, "Z", "+00:00");
        if (auto at = until.empty() ? std::nullopt : from_iso(until)) {
            at->zoned = true;                               // one without a zone is UTC
            const double end = static_cast<double>(seconds_of(*at)) + at->micro / 1e6;
            if (end <= static_cast<double>(now_ms()) / 1000) kept.set("percent", real(0)), kept.set("resetsAt", "");
        }
        out.push(std::move(kept));
    }
    return out;
}

}

LimitsCache::LimitsCache(std::string file) : path(std::move(file)), data(path.empty() ? Json::object() : read_object(path)) {
    fetched_at = stamp(data["fetchedAtMs"]);
    limits = still_open(data["limits"]);
}
std::string LimitsCache::named(std::string_view agent, std::string_view identity) {
    const std::string root = cache_root();
    return root.empty() ? root : under(root, std::string(agent) + "-limits-" + sha256(identity).substr(0, 16) + ".json");
}
bool LimitsCache::younger_than(std::int64_t s) const {
    const std::int64_t age = now_ms() - fetched_at;
    return age >= 0 && age < s * 1000;
}
bool LimitsCache::fresh(bool force, bool allow_empty) const { return !force && younger_than(15) && (!limits.items.empty() || (allow_empty && fetched_at > 0)); }

std::int64_t LimitsCache::save(std::string_view agent, const Json &found, bool only_if_newer, const std::vector<std::pair<std::string, Json>> &more) {
    fetched_at = now_ms();
    data = Json::object();
    data.set("fetchedAtMs", static_cast<long long>(fetched_at));
    data.set("limits", found);
    for (const auto &[key, value] : more) data.set(key, value);
    const std::int64_t kept = only_if_newer ? stamp(read_object(path)["fetchedAtMs"]) : 0;
    if (!(kept > fetched_at && kept <= fetched_at + 300'000) && !write_json(path, dump(data) + "\n")) warn(agent, "could not write limits cache");
    limits = still_open(found);
    return fetched_at;
}

bool write_json(const std::string &path, std::string_view text) {
    if (path.empty()) return false;
    auto beside = Beside::of(path, 0600);
    return beside && write_all(beside->file(), text, path) && !::fchmod(beside->file().get(), 0644) && beside->keep();
}

QuietLock::QuietLock(const std::string &path) {
    constexpr int flags = O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK;
    fd = Fd(open_raw(AT_FDCWD, path, flags | O_EXCL, 0600));
    if (!fd && errno == EEXIST) fd = Fd(open_raw(AT_FDCWD, path, flags, 0600));
    if (!fd) return;
    const auto what = status(fd.get());
    if (!what || !S_ISREG(what->st_mode) || what->st_nlink == 0 || what->st_uid != ::geteuid() || (what->st_mode & 022U)) { fd.reset(); return; }
    int done;
    do done = ::flock(fd.get(), LOCK_EX); while (done && errno == EINTR);
    if (done) fd.reset();
}

std::vector<Account> registered_accounts(std::string_view agent) {
    const Json registry = read_object(under(agents_state(), "accounts/" + std::string(agent) + ".json"));
    std::vector<Account> out;
    if (registry["accounts"].type == Json::Array)
        for (const Json &a : registry["accounts"].items) if (a.is_object() && a["id"].truthy()) out.push_back({a, false, 95});
    if (out.size() < 2) return {};
    const Json &named = registry["active"].truthy() ? registry["active"] : out.front().entry["id"];
    const bool known = std::ranges::any_of(out, [&](const Account &a) { return a.entry["id"] == named; });
    const Json active = known ? named : out.front().entry["id"];
    const Json &limit = registry["threshold"];
    std::optional<double> threshold;
    if (limit.is_number() && std::isfinite(limit.num())) threshold = std::trunc(limit.num());
    else if (limit.is_string() && space_free_digits(strip(limit.text), 15)) threshold = float_of(limit.text);
    for (Account &a : out) {
        a.active = a.entry["id"] == active;
        if (threshold) a.threshold = static_cast<std::int64_t>(std::clamp(*threshold, 50.0, 100.0));
    }
    return out;
}

Json account_entry(const Account &account, const Limits &limits, const std::string &plan) {
    const Json &from = account.entry;
    Json out = Json::object();
    out.set("id", normal(from["id"]));
    out.set("label", str(from["label"].truthy() ? from["label"] : from["id"]));
    out.set("email", text_or(from["email"]));
    out.set("plan", plan.empty() ? text_or(from["plan"]) : plan);
    out.set("active", account.active);
    out.set("primary", from["primary"].truthy());
    out.set("limits", limits.limits);
    out.set("stale", !limits.live && !limits.limits.items.empty());
    out.set("fetchedAt", static_cast<long long>(limits.fetched_at));
    out.set("usageStatusText", limits.status);
    out.set("authHelpText", limits.help);
    out.set("retryAdvised", limits.retry);
    return out;
}

}
