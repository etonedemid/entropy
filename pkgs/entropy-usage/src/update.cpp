// Author: etonedemid
// entropy-agent-usage-update: every collector's record into its file. Those of our own are made here, by two threads that take only
// what processor and disk time is left; any other, and the script of a tool that is here, is started as before.
#include "usage.hpp"
#include <algorithm>
#include <atomic>
#include <linux/ioprio.h>
#include <mutex>
#include <sched.h>
#include <thread>

using namespace entropy;

namespace usage {
namespace {

constexpr std::string_view family = "entropy-agent-usage-", scripts = "/usr/lib/entropy/usage";

std::string desktop_folder() { const std::string path = environment("ENTROPY_PATH"); return path.empty() ? "/usr/share/entropy/desktop" : path; }
// The scripts import each other from $ENTROPY_PATH: they get a folder with the scripts in it.
std::string their_place() { return "ENTROPY_PATH=" + std::string(scripts) + "/tree"; }
std::string script_file(std::string_view agent) { return std::string(scripts) + "/" + std::string(family) + std::string(agent); }

List flags_of(const Options &options) {
    List out;
    if (options.force) out.emplace_back("--force");
    if (options.limits_only) out.emplace_back("--limits-only");
    return out;
}

// Is that file one of ours, or somebody's own collector?
bool ours(const std::string &path) {
    const auto fd = open_file(path);
    const std::string head = fd ? piece(*fd, 0, 256) : "";
    const std::string_view line = std::string_view(head).substr(0, head.find('\n'));
    return line == "#!/usr/bin/entropy-usage";
}

// With our output and errors, for as long as it takes.
int pass(List words) {
    detail::Plan plan;
    sigset_t usual;
    ::sigemptyset(&usual);
    ::sigaddset(&usual, SIGPIPE);
    ::posix_spawnattr_setsigdefault(&plan.how, &usual);
    ::posix_spawnattr_setflags(&plan.how, POSIX_SPAWN_SETSIGDEF);
    auto argv = detail::pointers(words);
    pid_t pid = -1;
    if (const int code = ::posix_spawnp(&pid, argv.front(), &plan.files, &plan.how, argv.data(), ::environ)) {
        note("cannot start " + words.front() + ": " + std::generic_category().message(code));
        return code == ENOENT ? 127 : 126;
    }
    Child child(pid, false);
    const auto code = child.wait(Deadline(std::chrono::hours(24)));
    return code ? *code : 1;
}

struct Job { std::string agent, path; };

class Round {
    const std::string folder;
    const List flags, around;
    Refresh &refresh;
    std::vector<Job> jobs;
    std::atomic<std::size_t> next = 0;
    std::atomic<bool> failed = false;

    // What a program printed, as $(...) has it, if it is worth writing.
    std::optional<std::string> from(const std::string &program, const std::string &place) {
        List words{program}, more = around;
        words.insert(words.end(), flags.begin(), flags.end());
        if (!place.empty()) more.push_back(place);
        auto said = run({.words = std::move(words), .time = std::chrono::minutes(30), .environment = std::move(more), .answer = true, .complain = true, .limit = 16U << 20U});
        if (!said || said->code) return std::nullopt;
        std::string &text = said->text;
        std::erase(text, '\0');
        while (text.ends_with('\n')) text.pop_back();
        if (text.empty()) return std::nullopt;
        const auto value = Json::parse(text);
        if (value) return value->truthy() || value->type == Json::Number || value->type == Json::String || value->type == Json::Array || value->is_object() ? std::optional(std::move(text)) : std::nullopt;
        // What our reader does not take may still be something to jq, which decided before.
        const auto judged = run({.words = {"jq", "-e", "."}, .time = seconds(60), .input = text});
        return judged && !judged->code ? std::optional(std::move(text)) : std::nullopt;
    }
    void one(const Job &job) {
        std::optional<std::string> text;
        if (ours(job.path)) {
            try {
                text = record(job.agent, refresh);
            } catch (const std::exception &e) {
                warn(job.agent, e.what());
            }
            if (!text) text = from(script_file(job.agent), their_place());
        } else text = from(job.path, "");
        if (!text) {
            note("entropy-agent-usage-update: " + job.agent + " collector failed");
            failed = true;
            return;
        }
        auto beside = Beside::of(under(folder, job.agent + ".json"), 0600);
        if (!beside || !write_all(beside->file(), *text + "\n", job.agent) || !beside->keep()) note("entropy-agent-usage-update: cannot write the record of " + job.agent), failed = true;
    }
    void work() {
        // Only this thread, and what it starts.
        const sched_param none{};
        ::sched_setscheduler(0, SCHED_IDLE, &none);
        ::syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, 0, IOPRIO_PRIO_VALUE(IOPRIO_CLASS_IDLE, 0));
        for (std::size_t n; (n = next++) < jobs.size();) one(jobs[n]);
    }
public:
    Round(std::string into, const Options &options, List more, Refresh &from_) : folder(std::move(into)), flags(flags_of(options)), around(std::move(more)), refresh(from_) {}
    void add(Job job) { jobs.push_back(std::move(job)); }
    // Whether all of them worked.
    bool go() {
        std::vector<std::jthread> workers;
        for (std::size_t i = 0; i < std::min<std::size_t>(2, jobs.size()); ++i) workers.emplace_back([this] { work(); });
        workers.clear();
        return !failed;
    }
};

}

int update(Words words) {
    const std::string folder = under(agents_state(), "usage"), accounts = under(agents_state(), "accounts"), programs = under(slashes(desktop_folder()), "bin");
    if (!make_folders(folder)) note("entropy-agent-usage-update: cannot make " + folder);
    Options options;
    List only, excluded;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words[i];
        if (word == "--force") options.force = true;
        else if (word == "--limits-only") options.limits_only = true;
        else if (word != "--except") only.push_back(word);
        else if (i + 1 >= words.size() || words[i + 1].empty()) { note("--except needs an agent"); return 1; }
        else excluded.push_back(words[++i]);
    }
    const auto wanted = [&](std::string_view agent) { return !std::ranges::contains(excluded, agent) && (only.empty() || std::ranges::contains(only, agent)); };

    // Accounts can be signed in to someone else since they were added.
    const std::string account_state = under(programs, "entropy-agent-account-state");
    if (is_folder(accounts)) (void)pass({account_state, "refresh"});

    const std::int64_t now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::string micro = std::to_string(now % 1'000'000);
    micro.insert(0, 6 - micro.size(), '0');
    Refresh refresh(options);
    // The scripts among them read Codex' rollouts once for all, by knowing when this refresh began.
    Round round(folder, options, {"ENTROPY_AGENT_USAGE_REFRESH_AT=" + std::to_string(now / 1'000'000) + "." + micro}, refresh);
    List names;
    for (const auto &entry : entries(programs)) if (entry.name.starts_with(family)) names.push_back(entry.name);
    std::ranges::sort(names);
    for (const auto &name : names) {
        const std::string agent = name.substr(family.size()), path = under(programs, name);
        if (agent != "update" && wanted(agent) && !::access(path.c_str(), X_OK)) round.add({agent, path});
    }
    const bool worked = round.go();

    // Fresh limits are when an account near a limit gets announced.
    for (const char *agent : {"claude", "codex", "grok"})
        if (wanted(agent) && is_file(under(accounts, std::string(agent) + ".json"))) (void)pass({account_state, "alert", agent});
    return worked ? 0 : 1;
}

int collector(std::string_view agent, Words words) {
    Options options;
    bool plain = true;
    for (const auto &word : words) {
        if (word == "--force") options.force = true;
        else if (word == "--limits-only") options.limits_only = true;
        else plain = false;
    }
    if (plain) {
        try {
            Refresh refresh(options);
            if (const auto text = record(agent, refresh)) return write_all(1, *text + "\n", "the record") ? 0 : 1;
        } catch (const std::exception &e) {
            warn(agent, e.what());
        }
    }
    // The tool is here, or something was asked that only the script knows.
    List all{script_file(agent)};
    all.insert(all.end(), words.begin(), words.end());
    auto around = detail::surroundings({their_place()});
    std::signal(SIGPIPE, SIG_DFL);
    auto argv = detail::pointers(all), envp = detail::pointers(around);
    ::execve(argv.front(), argv.data(), envp.data());
    const int code = errno;
    note("cannot start " + all.front() + ": " + std::generic_category().message(code));
    return code == ENOENT ? 127 : 126;
}

}
