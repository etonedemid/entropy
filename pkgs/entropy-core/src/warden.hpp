// Author: etonedemid
// What the warden watches: games (and the priorities that change while one runs), coding agents, and the memory they share.
#pragma once
#include "card.hpp"
#include "room.hpp"
#include <functional>
#include <unordered_map>

inline constexpr const char *AGENTS_SLICE = "app-agents.slice";

// Hyprland's two sockets: events to listen to, and a window list to ask for.
class Hypr {
public:
    int connect();                  // the event socket, or -1 while there is no Hyprland
    void close() { sock.reset(); }
    std::optional<bool> events();   // true when something happened to a window; nothing when Hyprland went away
    Json windows() const;
    int fd() const { return sock.get(); }
private:
    Fd sock;
    string dir, buffer;
};

// Which processes a walk has to look at: those that started a program since the walk before, or every one when that is not known.
struct Fresh {
    bool all = true;
    std::set<int> pids;
    bool any() const { return all || !pids.empty(); }
    void add(const Fresh &more) {
        all |= more.all;
        pids.insert(more.pids.begin(), more.pids.end());
        if (pids.size() > 4000) all = true;
        if (all) pids.clear();
    }
    // These, and those that KNOWN names, which may have ended or become something else.
    template <class Known> std::set<int> with(const Known &known) const {
        const vector<int> every = all ? proc::pids() : vector<int>(pids.begin(), pids.end());
        std::set<int> out(every.begin(), every.end());
        if (!all) for (const auto &[pid, _] : known) out.insert(pid);
        return out;
    }
};

class Games {
public:
    Hypr hypr;
    Json game = no_game();
    std::set<int> pids;
    std::set<int> windows;          // the programs with a window, at the last look
    // While the kernel reports new programs (follows_events), a walk is only worth doing after one started, and looks at the new ones.
    bool follows_events = false, stale = true;
    Fresh news;
    const Json &check(const Json &holders, bool walk);
    double next_walk() const;       // when a walk for news is due again
private:
    double seen = 0, walked = -1e18;
    int rank = 9;                   // where the label came from; lower is better
    std::map<int, std::optional<string>> launched;
};

// Lower the priority of background units while a game runs, and put it back.
namespace priorities {
bool apply(const std::set<int> &game_pids);     // false: there is more, call it again soon
void restore(const std::set<string> *only = nullptr);
}
void processes_under(const string &path, vector<int> &found);       // of a group in /sys/fs/cgroup, and of those in it

class Agents {
public:
    const string dir = runtime("agents.d");
    Json written;                   // the sessions agents.json holds; null before the first write
    Agents();
    Fresh news;                     // for the next scan
    void scan();                    // find the agents that have no hooks
    void sample();                  // guess working or idle from the processor time used since the last look
    void publish();                 // write agents.json when it changed
    void share(int pid);            // put an agent and all it started into app-agents.slice, whose memory they share
    bool take_back();               // the same for what an agent started and what then moved itself out; true: look again in a second
    static string scopes();         // the folder in which such a program shows up
    static bool in_slice(int pid);
    static void spare(int pid);     // a game that an agent started: for the kernel it is a program of the owner's again
    bool itself(int pid, const string &comm) const;     // an agent, and not something that one started
    double interval() const;        // seconds until the next look is worth taking, or 0 when only the hooks matter
private:
    struct Guess {
        string tool, project, cwd, state = "idle";
        long since = 0, start = 0;
        std::map<int, long> ticks;
        bool sampled = false;
        double at = 0, busy = 0;
    };
    struct Approval {
        long since = 0;
        std::set<int> seen;
        long started = 0;
    };
    Json hooked() const;
    long resumed(const Json &session);
    void limit(int pid, long start, const vector<int> &programs);
    std::map<int, Guess> guessed;
    Fresh before;                   // what the last scan looked at: a program may take its name only after a moment
    std::map<int, std::pair<string, long>> found;       // the agents without hooks, also those another one started, and since when
    std::map<string, Approval> approved;
    std::map<int, long> shared;     // programs that were asked to move, and when each started
    std::map<string, int> looked_at;        // scopes that programs made for themselves, and how often each was asked to come back
    bool asking = false;            // someone waits for a permission: look again soon
    double boot = 0;
};

// The agents' share of the memory: what the others leave, and an end for the program that takes more.
class Guard {
public:
    std::function<void(int fd)> hear;       // called with what the kernel will send its news to; EPOLLPRI
    double pace = 10;                       // seconds between two looks while nothing is near
    double look(const Agents &agents, const Games &game);      // returns the seconds until the next one
    void heard(int fd, bool broken);
    void rereads(double now) { reread_at = now; }       // the user manager reads its files again: our limit may be gone the next moment
    static string folder();                 // of the group in /sys/fs/cgroup
    static void restore();                  // the limit is the owner's again
    static void inform(const string &name, const string &rest, const string &size, bool ran_out);       // a note on the owner's screen; it may take its time
private:
    enum class Why : unsigned char { Short, Full, Over };       // memory runs out; they stand still at their limit; others need it
    struct Ended {
        string name;
        long holds;
        Why why;
    };
    void whose(long live, double now);
    bool note(long limit);
    void set(long live, long limit, double now);
    bool still_going(double now);
    bool end_one(const vector<room::Program> &there, const room::Memory &m, long limit, Why why, double now);
    bool end_writer(vector<room::Program> there, const room::Memory &m, long limit, long files, Why why, double now);
    bool end(const room::Choice &choice, const room::Memory &m, long limit, Why why, double now, const char *where);
    double tell(double now);
    Fd news_all, news_agents;               // the kernel's word that programs stand still for memory: all of them, and those in the group
    std::optional<long> ours;               // the MemoryHigh we asked for last
    long owner = room::NO_LIMIT, asked_from = 0, said_limit = 0;        // the MemoryHigh of the owner's: never more than that
    std::set<long> late;                    // what we asked for before that and never saw
    bool asked = false, complained = false;
    int unheard = 0;                        // how often in a row nothing came of asking
    double reread_at = -1e18, asked_at = -1e18, raised_at = -1e18, short_at = -1e18, ended_at = -1e18, nothing_until = -1e18, over_since = 0, stalls_at = 0;
    std::optional<room::Stalls> stalls;
    int stuck = 0;                          // looks in a row in which they stood still at the limit
    double said_nothing = -1e18;
    long nothing_with = 0;                  // what they held when there was nothing to end
    long stays = 0;                         // what they held when they stood still and nothing could be ended: files in /tmp, mostly
    int times = 1;                          // how much more room they get for it, when it happens again and again
    struct Written {                        // what each had written then, to know who fills /tmp
        double at;
        long files, room;
        std::map<int, std::pair<long, long>> by;
    };
    std::optional<Written> wrote;
    vector<Fd> going;
    std::set<int> spared;                   // the games of the last look
    vector<Ended> told;                     // ended, and the owner does not know yet
    double noted_at = -1e18;
};
