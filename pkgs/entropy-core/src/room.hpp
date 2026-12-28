// Author: etonedemid
// How much memory the agents may have, and which of their programs ends when it runs out. Numbers and lists go in and come out here;
// guard.cpp reads the files and acts. docs/warden.md, "Memory".
#pragma once
#include "sys.hpp"

namespace room {

inline constexpr long MIB = 1L << 20, GIB = 1L << 30, NO_LIMIT = LONG_MAX;
inline constexpr long STEP = 64 * MIB;          // limits are whole ones of these

// ---- what the kernel's files say --------------------------------------------------------------------------

// The number behind NAME (with its ':' or space) at the start of a line; nothing where there is none.
inline std::optional<long> value(std::string_view text, std::string_view name) {
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (!line.starts_with(name)) continue;
        line.remove_prefix(name.size());
        const auto found = words(line, 1);
        const auto n = found.empty() ? std::nullopt : number<long>(found.front());
        return n ? std::optional(std::clamp(*n, 0L, 1L << 50)) : std::nullopt;
    }
    return std::nullopt;
}

struct Memory {
    long total = 0, available = 0, swap = 0, swap_free = 0;
    long used() const { return total - available; }
    long swapped() const { return swap - swap_free; }
};
// /proc/meminfo, in bytes. "Available" is what is free or can be dropped at once, which is what systemd-oomd goes by too.
inline std::optional<Memory> memory_in(std::string_view text) {
    const auto kib = [&](std::string_view name) { return value(text, name).transform([](long n) { return n * 1024; }); };
    const auto total = kib("MemTotal:"), available = kib("MemAvailable:");
    if (!total || !available || *total < 64 * MIB) return std::nullopt;
    const long swap = kib("SwapTotal:").value_or(0);
    return Memory{*total, std::min(*available, *total), swap, std::min(kib("SwapFree:").value_or(0), swap)};
}

// What a group holds that cannot be dropped, from its memory.stat: its programs' own memory, files in memory, the kernel's for it.
inline long firm_in(std::string_view stat) {
    const auto n = [&](std::string_view name) { return value(stat, name).value_or(0); };
    return n("anon ") + n("shmem ") + n("sock ") + std::max(0L, n("kernel ") - n("slab_reclaimable "));
}

// memory.high and the like: a number of bytes, or "max".
inline std::optional<long> limit_in(std::string_view text) {
    const auto found = words(text, 2);
    if (found.size() != 1) return std::nullopt;
    if (found.front() == "max") return NO_LIMIT;
    const auto n = number<long>(found.front());
    return n && *n >= 0 ? n : std::nullopt;
}

// Memory that compressed swap takes, the third number of /sys/block/zram0/mm_stat.
inline long pool_in(std::string_view mm_stat) {
    const auto found = words(mm_stat, 3);
    return found.size() == 3 ? std::clamp(number<long>(found.back()).value_or(0), 0L, 1L << 50) : 0;
}

// For how long programs have stood still for want of memory, in microseconds, from a pressure file: "some" of them or all ("full").
struct Stalls {
    long some = 0, full = 0;
};
inline std::optional<Stalls> stalls_in(std::string_view text) {
    const auto total = [&](std::string_view kind) -> std::optional<long> {
        const size_t line = text.starts_with(kind) ? 0 : text.find("\n" + string(kind));
        if (line == text.npos) return std::nullopt;
        const std::string_view rest = text.substr(line), here = rest.substr(0, rest.find('\n', 1));
        const size_t at = here.find("total=");
        if (at == here.npos) return std::nullopt;
        const auto n = number<long>(words(here.substr(at + 6), 1).empty() ? std::string_view() : words(here.substr(at + 6), 1).front());
        return n ? std::optional(std::max(*n, 0L)) : std::nullopt;
    };
    const auto some = total("some "), full = total("full ");
    return some ? std::optional(Stalls{*some, full.value_or(0)}) : std::nullopt;
}

// ---- how much they may have -------------------------------------------------------------------------------

// Stays free for the owner: 10 GB, less on a small computer.
inline long reserve(long total) { return std::min(10 * GIB, total / 25 * 4); }
// Room to work in, beside what is there.
inline long elbow(long total) { return std::min(GIB, total / 8); }
// One agent can live with this. When it gets less than it has, the agents' own programs (OWN) have to fit in with room to work, and so does
// what no end of a program of theirs frees (STAYS): files in memory (/tmp), and programs of root's. That counts up to an eighth of the
// memory, or it could grow without a limit.
inline long least(long total, long own = 0, long stays = 0) {
    const long needs = std::clamp(own, 0L, total) + std::clamp(stays, 0L, total / 8);
    return std::max(std::min(2 * GIB, total / 4), needs ? needs + elbow(total) : 0);
}
// Not worth ending a program for.
inline long trifle(long total) { return std::max(64 * MIB, total / 256); }

// What is left for the agents when everybody else has what they need now, swapped out or not, and the owner the reserve.
// FIRM and SWAPPED: what the agents hold themselves. POOL: the memory that swap takes; it goes back when what is in it does.
inline long left_for_agents(const Memory &m, long firm, long swapped, long pool) {
    const long others = std::max(0L, m.used() - firm - pool) + std::max(0L, m.swapped() - swapped);
    return m.total - others - reserve(m.total);
}

// Their limit. MOST: where the kernel itself begins to end programs. The guard begins a little below it, because the kernel ends whatever
// is biggest, the agent too. OWNER: a MemoryHigh of the owner's. LEAST wins over what is left, and never over those two.
inline long limit_for(long left, long least, long most, long owner) {
    const long top = std::min(most == NO_LIMIT ? NO_LIMIT : most - most / 32, owner);
    const long wanted = std::min(std::max(left, least), top);
    return wanted == NO_LIMIT ? NO_LIMIT : std::max(wanted / STEP, 1L) * STEP;
}

// The next limit, on the way from NOW to WANTED: down at once, up by steps. The same as NOW when a change is not worth it.
inline long next_limit(long now, long wanted, long total, bool may_rise) {
    const long worth = std::max(2 * STEP, total / 128);
    if (now == NO_LIMIT || wanted == NO_LIMIT) return wanted;
    if (wanted < now) return now - wanted >= worth ? wanted : now;
    if (!may_rise || wanted - now < worth) return now;
    return std::min(wanted, now + std::max(worth, total / 32 / STEP * STEP));
}

// ---- when one has to end ----------------------------------------------------------------------------------

// So much, and it is time: a fifth of the memory. On a computer with more than 80 GB, 16 GB (or an eighth) still are enough to be in time.
inline long soon(long total) { return std::min(total / 5, std::max(16 * GIB, total / 8)); }

// So little that the kernel ends programs any moment, however full swap is.
inline long at_once(long total) { return soon(total) / 8 * 5; }

// Memory runs out for everybody: over 80 % in use and swap over 70 % full. systemd-oomd acts from 90 % of both, and then it ends the
// program with the most in swap, which is never an agent's: they have no swap. Without swap, or when it fills more slowly than memory does,
// it is the kernel that ends programs, once nothing is left: with 12.5 % left there is no more waiting for swap.
inline bool runs_out(const Memory &m) {
    const bool swapped_out = m.swap >= 64 * MIB && m.swapped() / 7 > m.swap / 10;
    return m.available < (swapped_out ? soon(m.total) : at_once(m.total));
}
// What can be given away without coming near that: half of what is above it.
inline long to_spare(const Memory &m) { return std::max(0L, m.available - at_once(m.total)) / 2; }
// Not yet, but worth another look soon.
inline bool gets_tight(const Memory &m) { return m.available < soon(m.total) / 2 * 3; }
// How long that look may wait, in seconds. A program fills 2 GB in one, so on a small computer everything is over within the second. The
// kernel is no help there: what it tells an ordinary user of programs that stand still comes up to two seconds late.
inline double next_look(const Memory &m) {
    return std::clamp(static_cast<double>(m.available) / static_cast<double>(2 * GIB), 0.2, m.available < soon(m.total) ? 1.0 : gets_tight(m) ? 2.0 : 60.0);
}

// ---- which one --------------------------------------------------------------------------------------------

struct Program {
    int pid = 0, parent = 0;
    long start = 0, holds = 0;          // bytes
    string name;
    bool keep = false;                  // an agent, a game of the owner's, or not ours to end: it never ends for this
    bool shown = false;                 // it has a window on the owner's desktop
};
struct Choice {
    vector<Program> programs;           // the one that is meant, then those under it
    long holds = 0;
};

// The biggest program that an agent started, with everything under it: a build is its make and all compilers, a browser is all of its
// processes. From the top of each such family it goes down as long as one child holds most of it, so that a test that eats memory ends and
// the shell or script around it can say so. Who is kept is never in it, and neither are the ones that only have such a one above them.
// What holds less than WORTH comes last. A program with a window counts a quarter: the owner may be working in it.
inline Choice biggest(const vector<Program> &all, long worth = 0) {
    std::map<int, const Program *> known;
    for (const Program &p : all) known.emplace(p.pid, &p);
    const auto one = [&](int pid) -> const Program & { return *known.at(pid); };
    std::map<int, vector<int>> under;
    vector<int> tops;
    std::set<int> around;               // those with an agent somewhere under them
    for (const auto &[pid, p] : known) {
        if (p->keep) {
            for (auto above = known.find(p->parent); above != known.end() && !above->second->keep && around.insert(above->first).second;)
                above = known.find(above->second->parent);
            continue;
        }
        const auto above = known.find(p->parent);
        if (p->parent == pid || above == known.end() || above->second->keep) tops.push_back(pid);
        else under[p->parent].push_back(pid);
    }
    // Everybody after the one above. Two that name each other as the one above are below no top, and so are not looked at.
    vector<int> order = tops;
    std::set<int> shown;
    for (size_t i = 0; i < order.size(); ++i) {
        const int pid = order.at(i);
        if (one(pid).shown || shown.contains(one(pid).parent)) shown.insert(pid);
        if (const auto below = under.find(pid); below != under.end()) order.insert(order.end(), below->second.begin(), below->second.end());
    }
    struct Sum {
        long holds = 0, counts = 0;
    };
    std::map<int, Sum> family;
    for (size_t i = order.size(); i-- > 0;) {
        const int pid = order.at(i);
        const long own = std::clamp(one(pid).holds, 0L, 1L << 50);
        Sum sum{own, shown.contains(pid) ? own / 4 : own};
        if (const auto below = under.find(pid); below != under.end())
            for (const int c : below->second) {
                sum.holds = std::min(sum.holds + family.at(c).holds, 1L << 50);
                sum.counts = std::min(sum.counts + family.at(c).counts, 1L << 50);
            }
        family[pid] = sum;
    }
    const auto more = [&](int a, int b) {
        const Sum &x = family.at(a), &y = family.at(b);
        return std::pair(x.holds >= worth, x.counts) < std::pair(y.holds >= worth, y.counts);
    };
    const auto top = std::ranges::max_element(tops, more);
    if (top == tops.end()) return {};
    int at = *top;
    for (;;) {
        const auto below = under.find(at);
        if (below == under.end()) break;
        const int child = *std::ranges::max_element(below->second, more);
        // One that has an agent under it (tmux, a script that starts agents) does not end for what somebody else under it holds.
        const bool in_between = around.contains(at) && one(at).holds < family.at(child).holds;
        if (!in_between && (family.at(child).counts < family.at(at).counts / 5 * 3 || (family.at(at).holds >= worth && family.at(child).holds < worth))) break;
        at = child;
    }
    Choice out{.programs = {one(at)}, .holds = family.at(at).holds};
    for (size_t i = 0; i < out.programs.size(); ++i)
        if (const auto below = under.find(out.programs.at(i).pid); below != under.end())
            for (const int c : below->second) out.programs.push_back(one(c));
    return out;
}

// What a program has written since it started, less what went to a disk, from its /proc/PID/io: files in memory, and pipes.
inline long written_in(std::string_view io) { return std::max(0L, value(io, "wchar:").value_or(0) - value(io, "write_bytes:").value_or(0)); }

}
