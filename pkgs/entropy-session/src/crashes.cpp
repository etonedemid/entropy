// Author: etonedemid
// Crashes and programs that were closed for want of memory: systemd writes both into the journal, and the owner gets a notice. The service
// waits for the journal's own file of this user to grow; a short run of its own, `entropy-session do crash`, decides and tells.
#include "crash_names.hpp"
#include "helper.hpp"
#include <deque>
#include <regex.h>
#include <systemd/sd-journal.h>

namespace entropy::session {
namespace {

constexpr std::string_view crash_id = "fc2e22bc6ee647b6b90729ab34a250b1", oomd_id = "d989611b15e44c9dbf31e3c81256e4ed", oom_id = "fe6faa94e7774663a0da52717891d8ef";      // systemd/sd-messages.h
const std::string robot = "\U000f16a1", memory = "\U000f035b";

long long clock_now() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

// What was told and when, one "SECONDS<tab>WHAT" a line, so that a program that crashes in a loop is told once in a while.
class Told {
    std::string file = state_folder() + "/told";
    std::map<std::string, long long> when;
public:
    Told() {
        std::string text = text_of(file, 1U << 20U);
        for (std::string_view line : lines(text)) if (std::size_t tab = line.find('\t'); tab != std::string_view::npos)
            if (auto time = number<long long>(line.substr(0, tab))) when[std::string(line.substr(tab + 1))] = *time;
    }
    [[nodiscard]] long long last(const std::string &what) const { auto found = when.find(what); return found == when.end() ? 0 : found->second; }
    // A time that is still to come was written before the clock was set right, and says nothing.
    [[nodiscard]] bool lately(const std::string &what, int seconds) const { long long ago = clock_now() - last(what); return ago >= 0 && ago < seconds; }
    void now(const std::string &what, long long time) {
        when[what] = time;
        std::string text;
        for (const auto &[name, at] : when) if (std::llabs(clock_now() - at) < 86400) text += std::to_string(at) + "\t" + name + "\n";
        if (auto kept = write_file(file, text); !kept) log(kept.error().text);
    }
};

std::string words_for(const std::string &key, const std::string &name = {}) {
    std::vector<std::string> ask{"entropy-i18n", key};
    if (!name.empty()) ask.push_back(name);
    auto got = run({.words = ask, .time = ms(10000), .answer = true});
    std::string text = got ? got->text : key;
    while (text.ends_with('\n')) text.pop_back();
    return text;
}
// The shell shows notices, so after a crash of the shell itself there is nobody for a moment.
bool shown(std::vector<std::string> notice) {
    auto there = run({.words = {"entropy-notification-wait"}, .time = ms(60000)});
    if (!there || there->code) return false;
    notice.insert(notice.begin(), {"entropy-notification-send", "--urgency", "critical", "--glyph"});
    auto sent = run({.words = notice, .time = ms(30000)});
    return sent && sent->code == 0;
}

bool matches(const std::string &pattern, const std::string &text) {
    regex_t compiled{};
    if (pattern.empty() || ::regcomp(&compiled, pattern.c_str(), REG_EXTENDED | REG_NOSUB)) return false;
    bool found = !::regexec(&compiled, text.c_str(), 0, nullptr, 0);
    ::regfree(&compiled);
    return found;
}

// The name the owner knows it by.
std::string known_name(std::string id) {
    if (id == "xdg-terminal-exec") {
        auto got = run({.words = {id, "--print-id"}, .time = ms(5000), .answer = true});
        std::string text = got ? got->text : "";
        std::string_view terminal = first_line(text);
        terminal = terminal.substr(0, terminal.find(':'));
        if (terminal.ends_with(".desktop")) terminal.remove_suffix(8);
        if (!terminal.empty()) id = terminal;
    }
    if (id.empty() || id.contains('/')) return id;
    std::string own = environment("XDG_DATA_HOME"), all = environment("XDG_DATA_DIRS", 1U << 16U);
    all = (own.empty() ? home() + "/.local/share" : own) + ":" + (all.empty() ? "/usr/local/share:/usr/share" : all);
    for (std::string_view rest = all; !rest.empty();) {
        std::string folder(rest.substr(0, rest.find(':')));
        rest.remove_prefix(std::min(rest.size(), folder.size() + 1));
        for (const std::string &name : {id, id.ends_with("-stable") ? id.substr(0, id.size() - 7) : id, lower(id)}) {
            std::string file = text_of(folder + "/applications/" + name + ".desktop", 1U << 20U);
            if (std::string found = desktop_name(file); !found.empty()) return found;
        }
    }
    return std::ranges::count(id, '.') >= 2 ? id.substr(id.rfind('.') + 1) : id;
}

// OOMPolicy=continue: only a part of the program was stopped, and the rest goes on.
bool goes_on(const std::string &unit) {
    auto got = run({.words = {"systemctl", "--user", "show", "--property=OOMPolicy", "--property=ActiveState", "--", unit}, .time = ms(10000), .answer = true});
    std::string text = got ? got->text : "";
    auto all = lines(text);
    auto says = [&](std::string_view line) { return std::ranges::find(all, line) != all.end(); };
    return says("OOMPolicy=continue") && says("ActiveState=active");
}

int out_of_memory(const std::string &unit, bool kernel, long long at) {
    Told told;
    told.now("memory", at);
    std::string id = unit_program(unit), name = id.empty() ? id : known_name(id);
    bool part = kernel && !unit.empty() && goes_on(unit);
    std::string key = "memory " + (name.empty() ? "?" : name) + (part ? " in part" : "");
    if (told.lately(key, seconds_from("ENTROPY_CRASH_DEDUPE_SECONDS", 60, 0))) return 0;
    std::string body = part ? (name.empty() ? words_for("oom.stoppedProcessGeneric") : words_for("oom.stoppedProcess", name)) : name.empty() ? words_for("oom.closedGeneric") : words_for("oom.closed", name);
    if (!shown({memory, words_for("oom.title"), body})) return 1;
    told.now(key, clock_now());
    return 0;
}

int crashed(const std::string &pid, const std::string &comm, const std::string &exe, const std::string &signal, long long at) {
    // The notice offers a diagnosis, so there is nothing to offer before an agent was chosen.
    auto agent = run({.words = {"entropy-default-agent"}, .time = ms(10000), .answer = true});
    if (!agent || trim(std::string_view(agent->text)).empty()) return 0;
    Told told;
    // What goes down with a program that was closed for want of memory is no news of its own.
    if (long long memory_at = told.last("memory"); memory_at && at >= memory_at - 1 && at - memory_at <= seconds_from("ENTROPY_OOM_CRASH_GRACE_SECONDS", 15, 0)) return 0;
    std::string name = program_name(exe, comm);
    if (matches(environment("ENTROPY_CRASH_IGNORE"), name) || name.starts_with("entropy-crash-") || name.starts_with("entropy-agent-") || is_file(state_home() + "/toggles/crash-ignore/" + name)) return 0;
    std::string key = "crash " + name;
    if (told.lately(key, seconds_from("ENTROPY_CRASH_DEDUPE_SECONDS", 60, 0))) return 0;
    // The details are words of their own: a program cannot pick a name that is taken for a command.
    if (!shown({robot, words_for("crash.processCrashed", name), words_for("crash.diagnose"), "--exec", "entropy-agent-crash", pid, name, exe.empty() ? "-" : exe, signal.empty() ? "-" : signal})) return 1;
    told.now(key, clock_now());
    return 0;
}

}

// `do crash memory UNIT KERNEL SECONDS` and `do crash crash PID COMM EXE SIGNAL SECONDS`
int do_crash(std::span<const std::string> what) {
    auto time = what.empty() ? std::nullopt : number<long long>(what.back());
    if (what.size() == 4 && what.front() == "memory") return out_of_memory(what[1], what[2] == "kernel", time.value_or(clock_now()));
    if (what.size() == 6 && what.front() == "crash") return crashed(what[1], what[2], what[3], what[4], time.value_or(clock_now()));
    return 2;
}

namespace {

class Crashes : public Helper {
    std::unique_ptr<sd_journal, With<sd_journal_close>> journal;
    // The last entry that was dealt with. By its place in the journal and not by the time: the clock may be set back. None: all is news.
    std::optional<std::string> cursor;
    std::string file = state_folder() + "/crashes";
    std::vector<std::string> folders;
    bool apart = false, turned = false;
    std::vector<Source> places, growing;
    Source later;
    struct News { std::vector<std::string> words; int tries = 0; };
    std::deque<News> waiting;
    Source again;
    Job job;

    std::string field(const std::string &name) {
        const void *data = nullptr;
        std::size_t size = 0;
        if (sd_journal_get_data(journal.get(), name.c_str(), &data, &size) < 0 || size <= name.size()) return {};
        return std::string(static_cast<const char *>(data), size).substr(name.size() + 1);
    }
    static std::string mine() { return "user-" + std::to_string(::getuid()) + ".journal"; }
    // This user's file of the journal, in either of its two places; where the journal is not kept apart, all there is.
    void open() {
        journal.reset();
        apart = std::ranges::any_of(folders, [&](const std::string &f) { return exists(f + "/" + mine()); });
        sd_journal *made = nullptr;
        if (int got = sd_journal_open(&made, SD_JOURNAL_LOCAL_ONLY | (apart ? SD_JOURNAL_CURRENT_USER : 0)); got < 0) return log("the journal cannot be read: " + std::generic_category().message(-got));
        journal.reset(made);
        (void)sd_journal_set_data_threshold(made, 1U << 20U);
        for (std::string_view id : {crash_id, oomd_id, oom_id}) { std::string match = "MESSAGE_ID=" + std::string(id); (void)sd_journal_add_match(made, match.data(), match.size()); }
        if (cursor && (cursor->empty() || sd_journal_seek_cursor(made, cursor->c_str()) >= 0)) return;
        // What is there at the beginning is no news.
        bool any = sd_journal_seek_tail(made) >= 0 && sd_journal_previous(made) > 0;
        note(any ? here() : "");
    }
    std::string here() {
        char *text = nullptr;
        if (sd_journal_get_cursor(journal.get(), &text) < 0) return {};
        std::unique_ptr<char, With<std::free>> owned(text);
        return text;
    }
    void watch() {
        growing.clear();
        for (const std::string &f : folders)
            for (const Entry &e : entries(f)) if (apart ? e.name == mine() : e.name.ends_with(".journal") && !e.name.contains('@')) growing.push_back(service.loop.changes(*this, f + "/" + e.name, IN_MODIFY, [this](std::uint32_t, const std::string &) { grew(); }));
    }
    // At once, and then again after two seconds. Until then the file is not even watched: a program that writes a lot does not keep us busy.
    void grew() {
        read();
        growing.clear();
        // A new file has nothing in it when it is made, and one like that is not opened: once more, now that it has.
        later = service.loop.after(*this, ms(2000), [this] { if (std::exchange(turned, false)) open(); watch(); read(); });
    }
    void read() {
        if (!journal || !cursor) return;
        if ((cursor->empty() ? sd_journal_seek_head(journal.get()) : sd_journal_seek_cursor(journal.get(), cursor->c_str())) < 0) return;
        for (int n = 0; n < 1000 && sd_journal_next(journal.get()) > 0; ++n) {
            if (!cursor->empty() && sd_journal_test_cursor(journal.get(), cursor->c_str()) > 0) continue;
            note(here());
            entry();
        }
    }
    // Up to where the journal was read, in this session: what crashes while the service starts anew is told after it, the service too.
    void note(std::string upto) {
        cursor = std::move(upto);
        if (service.alone) return;
        if (auto kept = write_file(file, environment("HYPRLAND_INSTANCE_SIGNATURE") + "\n" + *cursor + "\n"); !kept) log(kept.error().text);
    }
    void entry() {
        std::uint64_t at = 0;
        (void)sd_journal_get_realtime_usec(journal.get(), &at);
        if (number<unsigned>(field("_UID")) != ::getuid() || is_file(state_home() + "/toggles/crash-capture-off")) return;
        std::string id = field("MESSAGE_ID"), unit = clean(field("USER_UNIT"));
        if (id != crash_id) {
            // A slice is told as well when one of its units was meant.
            if (unit.ends_with(".slice")) return;
            tell({"crash", "memory", unit, id == oom_id ? "kernel" : "oomd", std::to_string(at / 1000000)});
            return;
        }
        std::string pid = field("COREDUMP_PID"), exe = clean(field("COREDUMP_EXE")), when = field("COREDUMP_TIMESTAMP");
        if (!number<unsigned>(pid) || cmake_probe(exe) || agents_test(field("COREDUMP_ENVIRON"), exe, clean(field("COREDUMP_CWD")), clean(field("COREDUMP_ROOT")))) return;
        tell({"crash", "crash", pid, clean(field("COREDUMP_COMM")), exe, clean(field("COREDUMP_SIGNAL_NAME")), std::to_string(number<std::uint64_t>(when).value_or(at) / 1000000)});
    }
    // One after the other: a notice waits for the shell, and the next may be the same.
    void tell(std::vector<std::string> what) {
        if (waiting.size() < 64) waiting.push_back({std::move(what)});
        next();
    }
    void next() {
        if (job.busy() || again || waiting.empty()) return;
        News one = std::move(waiting.front());
        waiting.pop_front();
        job.start(service.loop, *this, chore(one.words, ms(180000)), [this, one](int code, const std::string &) {
            // 1: there was no shell to show it. After a crash of Hyprland there is none until its owner has read what it says.
            if (code == 1 && one.tries < 6) {
                waiting.push_front({one.words, one.tries + 1});
                again = service.loop.after(*this, ms(30000LL << one.tries), [this] { again.reset(); next(); });
            } else next();
        });
    }

public:
    using Helper::Helper;
    Result<> start() override {
        std::string machine = text_of("/etc/machine-id", 64);
        for (const char *at : {"/var/log/journal/", "/run/log/journal/"}) folders.push_back(at + std::string(trim(machine)));
        std::string text = service.alone ? "" : text_of(file, 4096);
        auto kept = lines(text);
        if (kept.size() == 2 && kept[0] == environment("HYPRLAND_INSTANCE_SIGNATURE")) cursor = kept[1];
        open();
        // A file that is full gets another name, and a new one takes its place. Old ones are deleted for room, which there is none of before
        // we let go of them.
        for (const std::string &f : folders)
            if (exists(f)) places.push_back(service.loop.changes(*this, f, IN_CREATE | IN_MOVED_TO | IN_DELETE, [this](std::uint32_t what, const std::string &name) {
                bool deleted = what & IN_DELETE;
                if (!name.ends_with(".journal") || name.contains('@') != deleted) return;
                turned = true;
                if (!deleted) open();
                grew();
            }));
        grew();
        return {};
    }
    void renamed() override { if (cursor) note(*cursor); }
};

}
std::unique_ptr<Helper> crashes(Service &service) { return std::make_unique<Crashes>(service, names[5], 'c'); }

}
