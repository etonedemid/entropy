// Author: etonedemid
// The agents' share of the memory: as much as everybody else leaves. And when memory runs out all the same, the biggest program that an
// agent started ends, before systemd-oomd or the kernel choose one of the owner's. What is decided is in room.hpp. docs/warden.md, "Memory".
#include "room.hpp"
#include "warden.hpp"
#include <cmath>
#include <csignal>
#include <cstring>
#include <span>
#include <sys/syscall.h>

using room::NO_LIMIT;

namespace {

constexpr double SELDOM = 600, RARELY = 60, SOON = 2, NOW_AND_AGAIN = 1, HARDLY = 0.3;
constexpr double ON_ITS_WAY = 5;        // the manager has this long to do what it was asked for, and an ended program to be gone
constexpr double AFTER_SHORT = 30;      // no more for the agents until memory has been fine for this long

string kept_at() { return runtime("agents-memory.json"); }

string gib(long bytes) {
    std::array<char, 32> buf{};
    const auto end = std::to_chars(buf.begin(), buf.end(), static_cast<double>(bytes) / static_cast<double>(room::GIB), std::chars_format::fixed, 1);
    return end.ec == std::errc() ? string(buf.begin(), end.ptr) : "?";
}
string setting(long limit) { return "MemoryHigh=" + (limit == NO_LIMIT ? "infinity" : std::to_string(limit)); }
vector<string> set_limit(long limit) { return {"set-property", "--runtime", AGENTS_SLICE, setting(limit)}; }

// What compressed swap takes of the memory.
long swaps_pool() {
    static const string blocks = env("ENTROPY_BLOCK", "/sys/block");
    long sum = 0;
    for (int i = 0; i < 4; ++i) {
        const auto text = read_file(blocks + "/zram" + std::to_string(i) + "/mm_stat");
        if (!text) break;
        sum += room::pool_in(*text);
    }
    return sum;
}

// What the owner calls it: the script, where the program only runs one. One plain word, never more of its command line.
string name_of(int pid, const string &comm) {
    string name = comm;
    const vector<string> args = proc::argv(pid);
    if (args.size() > 1 && !args[1].starts_with("-"))
        for (const char *runs : {"python", "node", "bash", "sh", "zsh", "fish", "perl", "ruby", "java"})
            if (comm.starts_with(runs)) {
                name = base(args[1]);
                break;
            }
    string out;
    for (const char c : name)
        if (out.size() < 40) out += c >= ' ' && c < 0x7f ? c : '?';
    return out.empty() ? "?" : out;
}

// Tells us, at most once in two seconds, when programs stood still for want of memory for MS of them. Windows of two seconds are what the
// kernel gives to everybody.
Fd stall_news(const string &path, int ms) {
    if (getenv("ENTROPY_PROC")) return Fd();
    Fd fd(open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC));
    const string wish = "some " + std::to_string(ms * 1000) + " 2000000";
    if (fd && write(fd.get(), wish.c_str(), wish.size() + 1) < 0) fd.reset();
    return fd;
}

}

string Guard::folder() { return Agents::scopes() + "/" + AGENTS_SLICE; }

// Everything in the agents' slice, with what it holds. MAPPED counts files that it has mapped as well. ALIEN gets what programs of root's
// hold: an agent may use sudo, and nobody here may end those, or should (pacman).
static vector<room::Program> programs_in(const string &folder, const Agents &agents, const Games &known, bool mapped, long &alien) {
    const std::set<int> &games = known.pids;
    vector<int> pids;
    processes_under(folder, pids);
    vector<room::Program> out;
    for (const int pid : pids) {
        const auto s = pid > 0 ? proc::stat(pid) : std::nullopt;
        if (!s) continue;
        const bool mine = proc::mine(pid);
        const string status = proc::raw(pid, "status");
        room::Program p{.pid = pid, .parent = s->ppid, .start = s->start, .holds = 0, .name = s->comm, .keep = false, .shown = known.windows.contains(pid)};
        for (const char *what : {"RssAnon:", "RssShmem:", "VmSwap:", "RssFile:"})
            if (mapped || std::string_view(what) != "RssFile:") p.holds += std::min(room::value(status, what).value_or(0), 1L << 38) * 1024;
        if (!mine) alien += p.holds;
        p.keep = !mine || pid == getpid() || agents.itself(pid, s->comm) || games.contains(pid);
        out.push_back(std::move(p));
    }
    // A game that an agent started for the owner is the owner's, with what is under it and the launcher above it.
    std::map<int, int> above;
    for (const auto &p : out) above[p.pid] = p.parent;
    std::set<int> around;
    for (const int game : games)
        for (int p = game, steps = 0; above.contains(p) && steps < 40; p = above[p], ++steps) around.insert(p);
    for (auto &p : out) {
        p.keep |= around.contains(p.pid);
        for (int a = p.parent, steps = 0; !p.keep && above.contains(a) && steps < 40; a = above[a], ++steps) p.keep = games.contains(a);
    }
    return out;
}

// What was asked for and what it was before, written down before the change: a crash can still undo it.
bool Guard::note(long limit) {
    Json file = Json::object();
    file.set("limit", limit);
    if (owner != NO_LIMIT) file.set("before", owner);
    if (write_json(kept_at(), file)) return true;
    if (!complained) fprintf(stderr, "cannot write %s: %s\n", kept_at().c_str(), strerror(errno));
    complained = true;
    return false;
}

// LIVE is not what we set: the owner set it, or the manager read its files again. That is as far as we go, from now on.
void Guard::whose(long live, double now) {
    if (!ours) {
        const Json file = read_json(kept_at(), Json::object());
        if (!file["limit"].is_int()) {
            owner = live;
            return;
        }
        ours = file["limit"].integer();
        owner = file["before"].is_int() ? std::max(file["before"].integer(), 0L) : NO_LIMIT;
    }
    if (live == *ours) {
        asked = complained = false, unheard = 0;
        late.clear();
        return;
    }
    if (asked && live != asked_from && late.contains(live)) {       // what we asked for before that comes only now
        ours = live, asked = complained = false, unheard = 0;
        return;
    }
    const bool forgot = reread_at >= asked_at;          // the manager read its files again before we saw our number
    if (asked && live == asked_from && now - asked_at < ON_ITS_WAY && !forgot) return;
    if (asked && live == asked_from) {
        if (forgot || ++unheard < 2) {
            late.insert(*ours), asked = false;
            return;
        }
        if (!complained) fprintf(stderr, "the memory of the agents cannot be limited: the user manager does not take %s\n", setting(*ours).c_str());
        complained = true;
        return;
    }
    asked = false;
    owner = live;
}

void Guard::set(long live, long limit, double now) {
    if (asked && now - asked_at < (complained ? RARELY : ON_ITS_WAY)) return;
    if (!note(limit)) return;
    if (limit > live) raised_at = now;
    // The manager answers only after it has dropped what is over the limit, which can take a second: nobody waits for it here.
    vector<string> ask = set_limit(limit);
    ask.insert(ask.begin(), {"systemctl", "--user"});
    send_off(ask);         // not begun is as good as not taken: whose() sees that nothing came of it
    if (asked && ours) late.insert(*ours);
    ours = limit, asked = true, asked_at = now, asked_from = live;
}

// The programs that were ended and are not gone yet.
bool Guard::still_going(double now) {
    std::erase_if(going, [](const Fd &fd) {
        pollfd p{fd.get(), POLLIN, 0};
        return poll(&p, 1, 0) > 0;
    });
    if (going.empty()) return false;
    if (now - ended_at < ON_ITS_WAY) return true;
    going.clear();      // held up by the kernel, a disk that is gone for example
    return false;
}

bool Guard::end_one(const vector<room::Program> &there, const room::Memory &m, long limit, Why why, double now) {
    const room::Choice choice = room::biggest(there, room::trifle(m.total));
    if (choice.programs.empty() || choice.holds < room::trifle(m.total)) return false;
    return end(choice, m, limit, why, now, "");
}

// Files in /tmp belong to no program, but one may be filling it: the program that wrote most since they last stood still, when that is much of
// what came. ROOM: they were given some then. Otherwise little is enough, for they can hardly write any more.
bool Guard::end_writer(vector<room::Program> there, const room::Memory &m, long limit, long files, Why why, double now) {
    if (!wrote || now - wrote->at > RARELY) return false;
    const long came = files - wrote->files;
    if (came < (wrote->room ? wrote->room / 2 : room::trifle(m.total) / 16)) return false;
    std::map<int, long> all;
    for (room::Program &p : there) {
        const auto before = wrote->by.find(p.pid);
        const long sum = room::written_in(proc::raw(p.pid, "io"));
        all[p.pid] = sum;
        p.holds = p.keep ? 0 : std::max(0L, before != wrote->by.end() && before->second.first == p.start ? sum - before->second.second : sum);
    }
    room::Choice choice = room::biggest(there, came / 4);
    if (choice.programs.empty() || choice.holds < came / 4) return false;
    choice.holds = 0;       // it is told what they have written in all
    for (const room::Program &p : choice.programs) choice.holds = std::min(choice.holds + all[p.pid], files);
    return end(choice, m, limit, why, now, " in files in /tmp or the like");
}

bool Guard::end(const room::Choice &choice, const room::Memory &m, long limit, Why why, double now, const char *where) {
    // From the top down, so that nobody starts anew what has just ended. The number may belong to another program by now: what is behind the
    // descriptor is looked at once more before it ends.
    const room::Program &first = choice.programs.front();
    const string name = name_of(first.pid, first.name);
    size_t count = 0;
    for (const room::Program &p : choice.programs) {
        Fd fd(static_cast<int>(syscall(SYS_pidfd_open, p.pid, 0)));
        const auto s = fd ? proc::stat(p.pid) : std::nullopt;
        if (!s || s->start != p.start || !Agents::in_slice(p.pid) || !proc::mine(p.pid)) continue;
        if (syscall(SYS_pidfd_send_signal, fd.get(), SIGKILL, nullptr, 0)) continue;
        going.push_back(std::move(fd));
        ++count;
    }
    if (!count) return false;
    ended_at = now;
    string because = "they may have " + gib(limit) + " GB";
    if (why == Why::Short) because = gib(m.available) + " of " + gib(m.total) + " GB were left" +
                                     (m.swap ? " and swap was " + std::to_string(m.swapped() / (m.swap / 100 + 1)) + " % full" : "");
    if (why == Why::Over) because += " while others need the rest";
    const string under = count > 1 ? " and " + std::to_string(count - 1) + " under it" : "";
    const string line = "memory: ended " + name + " (" + std::to_string(first.pid) + under + "), started by an agent, with " + gib(choice.holds) + " GB" + where + ": " + because;
    printf("%s\n", line.c_str());
    told.push_back({name, choice.holds, why});
    return true;
}

// One note for all that ended in a row. A program of its own finds the words and says it (inform): nothing here may be waited for.
double Guard::tell(double now) {
    if (told.empty()) return INFINITY;
    const double due = std::max(ended_at + 3, noted_at + RARELY);
    if (now < due) return due - now;
    const auto most = std::ranges::max_element(told, {}, &Ended::holds);
    long sum = 0;
    for (const Ended &e : told) sum += e.holds;
    send_off({"/proc/self/exe", "--tell", most->name, std::to_string(told.size() - 1), gib(sum), most->why == Why::Short ? "short" : "full"});
    told.clear();
    noted_at = now;
    return INFINITY;
}

void Guard::inform(const string &name, const string &rest, const string &size, bool ran_out) {
    // Without the texts of this version it says the name of the text.
    const auto say = [](vector<string> words, const string &otherwise) {
        const string text = words.at(0);
        words.insert(words.begin(), "entropy-i18n");
        const Ran ran = command(words, 10);
        return ran.code || ran.text.empty() || ran.text.starts_with(text) ? otherwise : ran.text;
    };
    const string title = rest != "0" ? say({"guard.endedMore", name, rest}, "Ended " + name + " and " + rest + " more") : say({"guard.ended", name}, "Ended " + name);
    const string body = ran_out ? say({"guard.short", size}, "An agent used " + size + " GB and memory ran out.")
                                : say({"guard.full", size}, "An agent used " + size + " GB, more than there is for agents now.");
    (void)command({"entropy-notification-send", "-u", "low", "-g", "\U000f035b", title, body}, 10);
}

// One look at the memory. Returns how many seconds later the next one is worth it, unless there is news before.
double Guard::look(const Agents &agents, const Games &game) {
    const std::set<int> &games = game.pids;
    const double now = monotonic();
    const string at = folder();
    const auto file = [&](const char *name) { return read_file(at + "/" + name).value_or(""); };
    const auto live = room::limit_in(file("memory.high")), most = room::limit_in(file("memory.max")), current = room::limit_in(file("memory.current"));
    const auto memory = room::memory_in(read_file(proc::root() + "/meminfo").value_or(""));
    const double telling = memory && room::runs_out(*memory) ? SOON : tell(now);        // the owner hears of it once there is memory for that
    if (!live || !most || !current || !memory) {        // no agents, or no such files
        news_all.reset(), news_agents.reset();
        stalls.reset(), wrote.reset(), stuck = 0, over_since = 0, stays = 0, asked = false;
        return is_dir(at) ? RARELY : telling;
    }
    const room::Memory &m = *memory;
    if (!news_all && (news_all = stall_news("/proc/pressure/memory", 100))) hear(news_all.get());
    if (!news_agents && (news_agents = stall_news(at + "/memory.pressure", 500))) hear(news_agents.get());

    // What an agent starts is the first that the kernel ends (agents.cpp), but a game that it started for the owner is not.
    if (games != spared) std::ranges::for_each(spared = games, Agents::spare);

    // ---- the limit
    whose(*live, now);
    const string stat = file("memory.stat");
    const long files = room::value(stat, "shmem ").value_or(0);
    const long firm = room::firm_in(stat), swapped = room::limit_in(file("memory.swap.current")).value_or(0);
    const long left = room::left_for_agents(m, firm, swapped, m.swap ? swaps_pool() : 0);
    vector<room::Program> there;
    long least = room::least(m.total);
    if (left < firm) {          // it will be felt, so the agents' own programs count: they have to fit in
        long own = 0, alien = 0;
        there = programs_in(at, agents, game, false, alien);
        for (const auto &p : there) own += p.keep ? p.holds : 0;
        least = room::least(m.total, own - alien, files + alien);
    }
    const bool out = room::runs_out(m);
    bool hurry = false;
    if (out) short_at = now;
    const long wanted = room::limit_for(left, least, *most, owner);
    const long from = *live == NO_LIMIT && ours ? *ours : *live;
    long limit = room::next_limit(from, wanted, m.total, now - raised_at >= pace && now - short_at >= AFTER_SHORT);
    // They stood still and there was nothing to end. Nobody gets anything from that, and systemd-oomd ends a program for it when it lasts ten
    // seconds: they get room beside what stays, up to the owner's limit, but never what others may need the next moment.
    const auto beside = [&](long held) { return room::limit_for(0, held + std::min(room::elbow(m.total) * times, room::to_spare(m)), *most, owner); };
    stays = std::min(stays, firm);
    if (stays && beside(stays) >= limit + room::STEP) limit = beside(stays);
    if (limit != *live) {
        if (std::abs(limit - said_limit) >= m.total / 16) {
            printf("memory: %s GB for the agents\n", gib(limit).c_str());
            said_limit = limit;
        }
        set(*live, limit, now);
    }

    // ---- does one of them have to end?
    const long holds = std::min(limit, *most);
    const auto stalled = room::stalls_in(file("memory.pressure"));
    double some = 0, all = 0;
    bool measured = false;
    if (stalled) {
        const double since = now - stalls_at;
        measured = stalls && since >= 0.5 && since <= 3;
        if (measured) some = static_cast<double>(stalled->some - stalls->some) / 1e6 / since, all = static_cast<double>(stalled->full - stalls->full) / 1e6 / since;
        if (!stalls || since >= 0.5) stalls = stalled, stalls_at = now;
    }
    const bool full = *current >= holds - holds / 16;
    // At the limit and standing still: what they need does not fit. Files that were read and can be dropped are no reason, unless nobody
    // gets on any more for reading them again and again.
    const bool stands = full && measured && ((some >= 0.5 && firm >= holds / 4 * 3) || all >= 0.7);
    if (measured || !full) stuck = stands ? stuck + 1 : 0;
    const bool over = firm > holds + holds / 64 && m.available < room::reserve(m.total);
    if (!over) over_since = 0;
    else if (over_since == 0) over_since = now;

    if (still_going(now)) return HARDLY;
    const auto why = out ? std::optional(Why::Short) : stuck >= 2 ? std::optional(Why::Full) : over && now - over_since >= 3 ? std::optional(Why::Over) : std::nullopt;
    if (why && firm + swapped + (why == Why::Full ? *current : 0) >= room::trifle(m.total) && now >= ended_at + 1 &&
        (now >= nothing_until || firm >= nothing_with + room::trifle(m.total) / 2)) {
        long alien = 0;
        if (there.empty() || why == Why::Full) there = programs_in(at, agents, game, why == Why::Full, alien);
        if (end_one(there, m, holds, *why, now) || end_writer(there, m, holds, files, *why, now)) {
            stuck = 0, over_since = 0, stalls.reset(), wrote.reset();
            return HARDLY;
        }
        // Only the agents themselves, programs of root's, or files in memory: ending programs would help nobody.
        const bool again = wrote && now - wrote->at < RARELY, room = stuck >= 2 && room::to_spare(m) >= 2 * room::STEP && beside(firm) >= limit + room::STEP;
        if (room) times = again ? std::min(times * 2, 8) : 1, stays = firm, stuck = 0;
        if (now - said_nothing >= SELDOM) said_nothing = now, printf("memory: nothing to end: the agents hold %s GB, %s of it in files in /tmp or the like\n", gib(firm).c_str(), gib(files).c_str());
        if (!again || room) {
            wrote = Written{.at = now, .files = files, .room = room ? std::min(room::elbow(m.total), room::to_spare(m)) : 0, .by = {}};
            for (const auto &p : there)
                if (!p.keep) wrote->by[p.pid] = {p.start, room::written_in(proc::raw(p.pid, "io"))};
        }
        if (room) return HARDLY;        // with the new limit
        // Files that grow with nothing to slow them fill the rest in a second or two, so what each wrote is compared at once.
        hurry = out && !again && files >= room::trifle(m.total);
        nothing_until = now + (hurry ? HARDLY / 2 : files >= room::trifle(m.total) ? SOON : pace), nothing_with = firm;
    }
    // Also when they hold next to nothing: a test of theirs may start any moment, and fill what is left in seconds.
    double next = asked && !complained ? std::min(pace, NOW_AND_AGAIN) : pace;
    if (firm >= room::MIB) next = std::min(next, room::next_look(m));
    if (now >= nothing_until && (over || stands || (full && stalled && !measured))) next = std::min(next, NOW_AND_AGAIN);
    if (hurry || now - reread_at < 3) next = std::min(next, HARDLY);
    return std::min(next, std::max(telling, 0.05));
}

// The kernel has news about memory from FD.
void Guard::heard(int fd, bool broken) {
    if (!broken) return;
    if (fd == news_all.get()) news_all.reset();
    if (fd == news_agents.get()) news_agents.reset();       // the group is gone, and its file with it
}

void Guard::restore() {
    const Json file = read_json(kept_at(), Json::object());
    if (!file["limit"].is_int()) return;
    const auto live = room::limit_in(read_file(folder() + "/memory.high").value_or(""));
    // Only what is still ours is taken back. Without the group there is nobody to ask, but its next start would find our number.
    if (!live || *live == file["limit"].integer()) {
        vector<string> ask = set_limit(file["before"].is_int() ? std::max(file["before"].integer(), 0L) : NO_LIMIT);
        ask.insert(ask.begin(), {"systemctl", "--user"});
        if (command(ask, 5).code) return;       // or the next warden takes our number for the owner's
    }
    unlink(kept_at().c_str());
}
