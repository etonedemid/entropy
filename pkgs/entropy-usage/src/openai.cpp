// Author: etonedemid
// Codex: the record of entropy-agent-usage-codex. Codex itself is asked for the limits, over its own interface for programs, and
// alone knows how to renew its sign-in.
#include "usage.hpp"
#include <algorithm>

using namespace entropy;

namespace usage {
namespace {

constexpr std::string_view sign_in = "Run `codex login` to authenticate.", unavailable = "Codex limits unavailable";

std::string text_or(const Json &value) { return value.truthy() ? str(value) : std::string(); }
Json whole(std::int64_t n) { return static_cast<long long>(n); }

// ---- which Codex --------------------------------------------------------------------------------------------------------------------
std::string real(const std::string &path) { return resolved(path); }

// One that would install Codex first is none.
bool lazy(const std::string &path) {
    const std::string data = environment("MISE_DATA_DIR").empty() ? under(data_home(), "mise") : environment("MISE_DATA_DIR");
    std::error_code error;
    const std::string where = std::filesystem::absolute(path, error).lexically_normal().string();
    if (std::string(folder_of(where)) == under(data, "shims")) return true;
    if (is_link(path)) {
        const std::string mise = find_command("mise");
        return !mise.empty() && real(path) == real(mise);
    }
    const auto fd = open_file(path);
    const std::string head = fd ? piece(*fd, 0, 4096) : "";
    return head.contains("mise use") || head.contains("mise x ");
}
std::string find_codex() {
    const std::string path = search_path();
    for (std::string_view rest = path; !rest.empty();) {
        const std::string_view folder = rest.substr(0, rest.find(':'));
        rest.remove_prefix(std::min(rest.size(), folder.size() + 1));
        const std::string full = folder.empty() ? "codex" : std::string(folder) + "/codex";
        if (is_file(full) && !::access(full.c_str(), X_OK) && !lazy(full)) return full;
    }
    const std::string mise = find_command("mise");
    if (mise.empty()) return {};
    const auto said = run({.words = {mise, "which", "codex"}, .time = seconds(10), .environment = {"PATH=" + path, "MISE_OFFLINE=1"}, .answer = true});
    if (!said || said->code) return {};
    const std::string found(strip(said->text));
    return is_file(found) && !lazy(found) ? found : "";
}

// ---- who is signed in ---------------------------------------------------------------------------------------------------------------
Json claims_of(const Json &token) {
    if (!token.is_string() || std::ranges::count(token.text, '.') != 2) return Json::object();
    const std::size_t from = token.text.find('.') + 1, to = token.text.find('.', from);
    std::string bytes;
    unsigned bits = 0, have = 0;
    for (char c : std::string_view(token.text).substr(from, to - from)) {
        constexpr std::string_view digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
        const std::size_t at = digits.find(c);
        const unsigned value = at != std::string_view::npos ? static_cast<unsigned>(at) : c == '-' || c == '+' ? 62U : c == '_' || c == '/' ? 63U : 64U;
        if (value > 63) continue;
        bits = (bits << 6 | value) & 0xffffffU;
        if ((have += 6) >= 8) bytes += static_cast<char>(bits >> (have -= 8) & 0xffU);
    }
    auto value = Json::parse(bytes);
    return value && value->is_object() ? std::move(*value) : Json::object();
}

struct Home {
    std::string path;
    bool primary = true, named = true;                      // named: Codex is told the folder; else it finds it as always
    std::optional<Json> settings;                           // nothing where they are broken
    std::string token;                                      // out of the environment: only for the first account
    Home(std::string where, bool first, bool tell = true) : path(std::move(where)), primary(first), named(tell), token(first ? environment("CODEX_ACCESS_TOKEN", 1U << 16U) : "") {
        const std::string file = under(path, "config.toml");
        if (!exists(file)) settings = Json::object();
        else if (const auto text = read_file(file)) settings = toml(*text);
    }
    // Is the sign-in in a file? Else it is in a keyring that only Codex opens.
    [[nodiscard]] bool in_file() const { const std::string kind = settings ? text_or((*settings)["cli_auth_credentials_store"]) : "?"; return kind.empty() || kind == "file"; }
    [[nodiscard]] std::string auth() const { return under(path, "auth.json"); }
    [[nodiscard]] bool signed_in() const { return !token.empty() || !in_file() || is_file(auth()); }
    [[nodiscard]] bool api_key() const {
        if (!token.empty() || !in_file()) return false;
        const Json all = read_object(auth());
        if (all["auth_mode"].type != Json::Null) return all["auth_mode"].is_string() && all["auth_mode"].text == "apikey";
        return all["OPENAI_API_KEY"].truthy();
    }
    [[nodiscard]] std::string identity() const {
        if (!token.empty()) return "token:" + sha1(token);
        if (!in_file()) return {};
        const Json all = read_object(auth()), claims = claims_of(all["tokens"]["id_token"]);
        const Json &who = claims["https://api.openai.com/auth"];
        const std::string workspace = text_or(all["tokens"]["account_id"]), user = text_or(who["chatgpt_user_id"].truthy() ? who["chatgpt_user_id"] : who["user_id"]);
        return who.is_object() && !workspace.empty() && !user.empty() ? workspace + "\n" + user : "";
    }
    [[nodiscard]] std::string email() const { return token.empty() && in_file() ? text_or(claims_of(read_object(auth())["tokens"]["id_token"])["email"]) : ""; }
    [[nodiscard]] std::string cache() const {
        const std::string who = identity();
        return who.empty() ? "" : LimitsCache::named("codex", path + std::string(1, '\0') + who);
    }
};

// ---- the talk -----------------------------------------------------------------------------------------------------------------------
class Talk {
    std::optional<Child> child;
    pid_t pid = -1;
    Fd to, from, errors;
    std::string pending;
    std::optional<int> ended;
public:
    bool timed_out = false;
    std::string failure;                                    // why there was no answer

    Talk(const std::string &program, const Home &home_) {
        std::array<int, 2> in{}, out{};
        errors = Fd(::memfd_create("errors", MFD_CLOEXEC));
        if (::pipe2(in.data(), O_CLOEXEC)) { failure = "cannot talk to Codex"; return; }
        Fd theirs(in[0]);
        to = Fd(in[1]);
        if (::pipe2(out.data(), O_CLOEXEC)) { failure = "cannot talk to Codex"; return; }
        from = Fd(out[0]);
        Fd answers(out[1]);
        detail::Plan plan;
        plan.put(theirs, 0), plan.put(answers, 1);
        if (errors) plan.put(errors, 2); else plan.nothing(2, O_WRONLY);
        sigset_t usual;
        ::sigemptyset(&usual);
        for (int s : {SIGPIPE, SIGALRM, SIGINT, SIGTERM, SIGHUP}) ::sigaddset(&usual, s);
        ::posix_spawnattr_setsigdefault(&plan.how, &usual);
        ::posix_spawnattr_setpgroup(&plan.how, 0);
        ::posix_spawnattr_setflags(&plan.how, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETPGROUP);
        List words{program, "-s", "read-only", "-a", "on-request", "app-server"}, more{"PATH=" + search_path()};
        if (home_.named) more.push_back("CODEX_HOME=" + home_.path);
        List around = detail::surroundings(more);
        if (!home_.primary) std::erase_if(around, [](const std::string &v) { return v.starts_with("CODEX_ACCESS_TOKEN="); });
        auto argv = detail::pointers(words), envp = detail::pointers(around);
        if (const int code = ::posix_spawn(&pid, program.c_str(), &plan.files, &plan.how, argv.data(), envp.data())) { failure = "[Errno " + std::to_string(code) + "] " + std::generic_category().message(code) + ": '" + program + "'"; return; }
        child.emplace(pid, true);
    }
    ~Talk() { if (child && !ended) { ::kill(pid, SIGTERM); (void)over(seconds(1)); } }      // Child stops it for good if it still runs
    Talk(const Talk &) = delete;
    Talk &operator=(const Talk &) = delete;

    [[nodiscard]] bool started() const { return child.has_value(); }
    bool over(milliseconds time) {
        if (!ended) if (const auto code = child->wait(Deadline(time))) ended = *code;
        return ended.has_value();
    }
    bool say(std::string_view line, std::string_view method) {
        if (write_all(to, line, "Codex")) return true;
        failure = "Codex app-server exited before " + std::string(method);
        return false;
    }
    std::optional<Json> ask(int id, const std::string &method, std::string_view params, milliseconds time) {
        if (!say("{\"id\": " + std::to_string(id) + ", \"method\": \"" + method + "\", \"params\": " + std::string(params) + "}\n", method)) return std::nullopt;
        const Deadline until(time);
        for (;;) {
            for (std::size_t end; (end = pending.find('\n')) != std::string::npos;) {
                auto message = Json::parse(clean(std::string_view(pending).substr(0, end)));
                pending.erase(0, end + 1);
                if (message && message->is_object() && (*message)["id"].type == Json::Number && (*message)["id"].num() == id) return message;
            }
            pollfd ends{from.get(), POLLIN, 0};
            const int n = ::poll(&ends, 1, until.left());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { timed_out = true, failure = "Codex app-server did not answer " + method; return std::nullopt; }
            std::array<char, 1U << 16U> room;
            const ssize_t got = ::read(from.get(), room.data(), room.size());
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0 || pending.size() > (16U << 20U)) { failure = "Codex app-server exited before " + method; return std::nullopt; }
            pending.append(room.data(), static_cast<std::size_t>(got));
        }
    }
    // What to tell the owner. The program's own last words say more than ours.
    std::string help() {
        if (!over(seconds(1))) return failure.empty() ? std::string(sign_in) : failure.substr(0, 300);
        std::string all;
        const std::string said = errors ? clean(piece(errors, 0, 1U << 20U)) : "";
        for (std::string_view line : lines(said)) if (line = strip(line); !line.empty()) (all += all.empty() ? "" : " ") += line;
        if (all.empty()) return std::string(sign_in);
        std::size_t at = all.size(), n = 0;                 // the last 275 characters
        while (at > 0 && n < 275) if ((static_cast<unsigned char>(all[--at]) & 0xc0U) != 0x80U) ++n;
        return "codex app-server exited: " + all.substr(at);
    }
};

// ---- the answer ---------------------------------------------------------------------------------------------------------------------
std::optional<double> amount(const Json &value) {
    const auto n = value.type == Json::Number ? std::optional(value.num()) : value.is_string() ? float_of(value.text) : std::nullopt;
    return n && std::isfinite(*n) ? n : std::nullopt;
}
std::string moment_of(const Json &value) { const std::int64_t at = number(value); return at > 0 ? iso_utc(static_cast<double>(at)).value_or("") : ""; }
Json one_limit(const std::string &label, double part, const std::string &resets, const std::string &title) {
    Json out = Json::object();
    out.set("label", label);
    out.set("percent", usage::real(std::clamp(part, 0.0, 1.0)));
    out.set("resetsAt", resets);
    if (!title.empty()) out.set("title", title);
    return out;
}

std::string plan_name(const std::string &plan) {
    static const std::map<std::string_view, std::string_view> names{{"free", "Free"}, {"go", "Go"}, {"plus", "Plus"}, {"pro", "Pro 200"}, {"prolite", "Pro 100"}, {"promax", "Pro 500"}, {"team", "Business"},
        {"self_serve_business_usage_based", "Business"}, {"self_serve_business_prolite", "Business Premium"}, {"business", "Enterprise"}, {"enterprise_cbp_automation", "Enterprise (Automation)"},
        {"enterprise_cbp_usage_based", "Enterprise"}, {"ent26", "Enterprise"}, {"enterprise", "Enterprise"}, {"edu", "Edu"}, {"edu_plus", "Edu Plus"}, {"edu_pro", "Edu Pro"}};
    if (const auto at = names.find(plan); at != names.end()) return std::string(at->second);
    std::string out = plan;
    std::ranges::replace(out, '_', ' ');
    return out;
}

using Buckets = std::vector<std::pair<std::string, const Json *>>;
Buckets buckets_of(const Json &result) {
    Buckets out;
    if (const Json &all = result["rateLimitsByLimitId"]; all.is_object())
        for (std::size_t i = 0; i < all.items.size(); ++i) if (all.items[i].is_object()) out.emplace_back(all.keys[i], &all.items[i]);
    std::ranges::stable_sort(out, {}, [](const auto &b) { return b.first != "codex"; });
    if (out.empty() && result["rateLimits"].is_object()) out.emplace_back("codex", &result["rateLimits"]);
    return out;
}
Json limits_in(const Buckets &buckets, const Json &result) {
    Json out = Json::array();
    for (const auto &[id, bucket] : buckets) {
        const Json &named = (*bucket)["limitName"];
        const bool general = id == "codex" || (buckets.size() == 1 && !named.truthy());
        const std::string text = named.truthy() ? str(named) : id, name(strip(text));
        for (const char *key : {"primary", "secondary"}) {
            const Json &window = (*bucket)[key];
            const auto used = window.is_object() ? amount(window["usedPercent"]) : std::nullopt;
            if (!used) continue;
            const std::int64_t minutes = number(window["windowDurationMins"]);
            const std::string label = minutes == 10080 ? "Weekly (7-day)" : minutes && minutes % 60 == 0 ? std::to_string(minutes / 60) + "h window" : minutes ? std::to_string(minutes) + "m window" : "Limit";
            const std::string span = minutes >= 28 * 24 * 60 ? " Monthly" : minutes >= 24 * 60 ? " Weekly" : minutes > 0 ? " Session" : "";
            out.push(one_limit(label, *used / 100.0, moment_of(window["resetsAt"]), general ? "" : name + span));
        }
    }
    // A limit on money, which the first bucket that has one names.
    const Json *spend = nullptr;
    for (const auto &[id, bucket] : buckets) if (!spend && (*bucket)["individualLimit"].is_object()) spend = &(*bucket)["individualLimit"];
    if (!spend && result["rateLimits"]["individualLimit"].is_object()) spend = &result["rateLimits"]["individualLimit"];
    if (!spend) return out;
    const auto cap = amount((*spend)["limit"]), used = amount((*spend)["used"]), left = amount((*spend)["remainingPercent"]);
    if (cap && *cap > 0 && used) out.push(one_limit("Spend limit", *used / *cap, moment_of((*spend)["resetsAt"]), "Spend limit"));
    else if (left) out.push(one_limit("Spend limit", 1 - *left / 100, moment_of((*spend)["resetsAt"]), "Spend limit"));
    return out;
}
Json credits_in(const Json &result) {
    const Json &all = result["rateLimitResetCredits"]["credits"];
    std::int64_t available = 0, first = 0;
    if (all.type == Json::Array)
        for (const Json &c : all.items) {
            if (!c["status"].is_string() || c["status"].text != "available") continue;
            ++available;
            if (const std::int64_t at = number(c["expiresAt"]); at > 0 && (!first || at < first)) first = at;
        }
    if (!available) return {};
    Json out = Json::object();
    out.set("available", whole(available));
    out.set("nextExpiresAt", first ? iso_utc(static_cast<double>(first)).value_or("") : "");
    return out;
}

struct Asked { Limits limits; bool ok = false, transport = false; };
Asked ask_codex(const Home &where) {
    Asked out;
    Limits &l = out.limits;
    l.help = sign_in;
    const std::string program = find_codex();
    if (program.empty()) { l.status = unavailable, l.help = "codex not found in PATH"; return out; }
    if (!where.signed_in()) { l.status = "Waiting for auth"; return out; }
    if (where.api_key()) { l.help = "Signed in with an API key, which has no plan limits.", out.ok = true; return out; }
    Talk talk(program, where);
    if (!talk.started()) { l.status = unavailable, l.help = talk.failure.substr(0, 300); return out; }
    std::optional<Json> answer;
    if (talk.ask(1, "initialize", R"({"clientInfo": {"name": "entropy-agent-usage", "version": "1"}})", seconds(8)) && talk.say("{\"method\": \"initialized\", \"params\": {}}\n", "initialized"))
        answer = talk.ask(2, "account/rateLimits/read", "{}", seconds(8));
    if (!answer) {
        l.status = unavailable, l.help = talk.help();
        const std::string said = lower(l.help);
        out.transport = talk.timed_out || (said.starts_with("codex app-server exited:") && std::ranges::any_of(std::to_array<std::string_view>({"error sending request", "dns error", "failed to lookup address", "connection refused",
            "connection reset", "network is unreachable", "timed out"}), [&](std::string_view word) { return said.contains(word); }));
        return out;
    }
    if (const Json &error = (*answer)["error"]; error.is_object()) {
        const std::string message = text_or(error["message"]);
        if (lower(message).contains("auth")) l.status = "Waiting for auth";
        else l.status = unavailable, l.help = message;
        return out;
    }
    const Json &result = (*answer)["result"];
    const Buckets buckets = buckets_of(result);
    if (buckets.empty()) { l.status = unavailable, l.help = "Codex's app-server answered without its rate limits."; return out; }
    l.help.clear();
    std::string plan;
    for (const auto &[id, bucket] : buckets) if (plan.empty()) plan = text_or((*bucket)["planType"]);
    if (plan.empty()) plan = text_or(result["rateLimits"]["planType"]);
    if (plan.empty())
        if (const auto account = talk.ask(3, "account/read", "{}", seconds(2))) {
            const Json &who = (*account)["result"]["account"];
            plan = text_or(who["planType"].truthy() ? who["planType"] : who["type"]);
        }
    l.tier = plan_name(plan);
    l.limits = limits_in(buckets, result);
    l.reset_credits = credits_in(result);
    out.ok = true;
    return out;
}

Limits limits_of(const std::string &folder, bool force, bool primary, bool named) {
    const Home where(folder, primary, named);
    const std::string path = where.cache();
    LimitsCache cache(path);
    const bool kept = !path.empty(), any = !cache.limits.items.empty();
    if (kept && cache.fresh(force, true)) {
        Limits out;
        out.limits = cache.limits, out.tier = text_or(cache.data["tierLabel"]), out.live = true, out.fetched_at = cache.fetched_at;
        if (cache.data["resetCredits"].is_object()) out.reset_credits = cache.data["resetCredits"];
        return out;
    }
    Asked got = ask_codex(where);
    Limits &out = got.limits;
    // Somebody may have signed in as another while Codex answered.
    const bool same = kept && Home(folder, primary).cache() == path;
    if (got.ok) {
        out.live = true;
        out.fetched_at = same ? cache.save("codex", out.limits, false, {{"tierLabel", out.tier}, {"resetCredits", out.reset_credits}}) : now_ms();
        return out;
    }
    out.retry = got.transport;
    if (!same || (!any && cache.fetched_at <= 0)) return out;
    if (out.tier.empty()) out.tier = text_or(cache.data["tierLabel"]);
    if (any) {
        out.limits = cache.limits, out.fetched_at = cache.fetched_at;
        if (out.status == unavailable) out.status.clear();
    } else if (out.status == unavailable) out.status.clear(), out.help.clear();
    return out;
}

}

std::optional<std::string> codex_record(Refresh &refresh) {
    const Json stats = refresh.stats("codex");
    const bool force = refresh.options.force;
    const std::vector<Account> registered = registered_accounts("codex");
    Json accounts = Json::array();
    Limits limits;
    std::string account_name;
    bool chosen = false;
    for (const Account &a : registered) {
        const std::string folder = slashes(a.entry["home"].truthy() ? str(a.entry["home"]) : under(home(), ".codex"));
        const bool primary = a.entry["primary"].truthy();
        const Limits got = limits_of(folder, force, primary, true);
        Json entry = account_entry(a, got, got.tier);
        entry.set("resetCredits", got.reset_credits);
        if (const std::string email = Home(folder, primary).email(); !email.empty()) entry.set("email", email);
        if (a.active && !chosen) chosen = true, limits = got, limits.tier = entry["plan"].text, limits.stale = entry["stale"].flag, account_name = entry["email"].text;
        accounts.push(std::move(entry));
    }
    if (!chosen) {
        if (!find_command("codex").empty() || !find_codex().empty() || exists(codex_home()) || !environment("CODEX_ACCESS_TOKEN", 1U << 16U).empty() || number(stats["totalSessions"]) > 0) {
            limits = limits_of(codex_home(), force, true, false);
            limits.stale = !limits.live;
            account_name = Home(codex_home(), true).email();
        }
    }
    Json record = base_record("codex", "Codex");
    record.set("ready", number(stats["totalSessions"]) > 0 || !limits.limits.items.empty() || !registered.empty());
    record.set("hasLocalStats", true);
    for (std::size_t i = 0; i < stats.keys.size(); ++i) record.set(stats.keys[i], stats.items[i]);
    record.set("limits", limits.limits);
    record.set("tierLabel", limits.tier);
    record.set("usageStatusText", limits.status);
    record.set("authHelpText", limits.help);
    if (limits.reset_credits.truthy()) record.set("resetCredits", limits.reset_credits);
    if (!account_name.empty()) record.set("accountName", account_name);
    record.set("limitsStale", limits.stale);
    record.set("limitsFetchedAt", whole(limits.fetched_at));
    if (limits.retry) record.set("retryAdvised", true);
    if (!registered.empty()) {
        Json how = Json::object();
        how.set("threshold", whole(registered.front().threshold));
        record.set("accountSwitch", std::move(how));
        record.set("accounts", std::move(accounts));
    }
    return dump(normal(record));
}

}
