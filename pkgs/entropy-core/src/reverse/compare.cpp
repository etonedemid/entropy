// Author: etonedemid
#include "compare.hpp"
#include "signals.hpp"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>

namespace command {
namespace {

enum Kind : unsigned { CHANGED = 1, DELETED = 2, ADDED = 4, KEPT = 8, FOREIGN = 16, INSIDE = 32, BOTH = 64, LINKED = 128 };     // look inside, and on both sides; one of several names

struct Folder;
struct Found {
    std::string name;
    std::size_t place;                  // among the names of its folder
    unsigned kinds;
    std::unique_ptr<Folder> inside;
    std::unique_ptr<std::pair<ino_t, struct stat>> linked;      // its number then, and what it is
};
// What was found in one folder. Each part is written by one thread, and read when all are done.
struct Folder {
    std::string rel;
    bool both;
    bool foreign = false, deleted = false;
    std::atomic<long> denied = -1;      // the last name that could not be looked at: from there up to the first nothing is known
    std::vector<std::vector<Found>> parts{};
};
struct Name {
    std::string name;
    bool then, now;
};
struct Open {
    Fd then, now;
    std::vector<Name> names;
};
struct Task {
    Folder *folder;
    std::shared_ptr<const Open> open{};
    std::size_t part = 0;
};

constexpr std::size_t part_size = 1024;

bool is_denied(Errno code) { return code == EACCES || code == EPERM; }
bool is_gone(Errno code) { return code == ENOENT; }

class Walk {
    const Compare &what;
    const uid_t me = ::geteuid();
    std::set<std::string, std::less<>> mounted;
    dev_t disk = 0;
    Fd then_top, now_top;

    std::mutex lock;
    std::condition_variable wake, ended;
    std::vector<Task> tasks;                        // the last one first: few folders wait at a time
    std::size_t open = 0;                           // waiting and being worked on
    std::atomic<std::size_t> looked = 0;
    std::atomic<bool> halted = false, late = false;
    const std::optional<Deadline> until;
    Errno wrong = 0;

    void fail(Errno code) {
        const std::scoped_lock hold(lock);
        if (!wrong) wrong = code;
        halted = true;
        wake.notify_all();
        ended.notify_all();
    }
    void add(std::vector<Task> more) {
        if (more.empty()) return;
        const std::scoped_lock hold(lock);
        open += more.size();
        for (auto it = more.rbegin(); it != more.rend(); ++it) tasks.push_back(std::move(*it));
        if (more.size() > 1) wake.notify_all();
        else wake.notify_one();
    }

    Got<bool> same_bytes(int then, const std::string &a, int now, const std::string &b) {
        const Fd x(open_raw(then, a, O_RDONLY | O_NOFOLLOW | O_NONBLOCK));
        if (!x) return std::unexpected(errno);
        const Fd y(open_raw(now, b, O_RDONLY | O_NOFOLLOW | O_NONBLOCK));
        if (!y) return errno == ELOOP ? Got<bool>(false) : std::unexpected(errno);
        static thread_local std::vector<char> one(1UZ << 20U), other(1UZ << 20U);
        auto fill = [](const Fd &from, std::vector<char> &into) -> Got<std::size_t> {
            std::size_t have = 0;
            while (have < into.size()) {
                const auto room = std::span(into).subspan(have);
                const ssize_t n = ::read(from.get(), room.data(), room.size());
                if (n < 0 && errno == EINTR) continue;
                if (n < 0) return std::unexpected(errno);
                if (n == 0) break;
                have += static_cast<std::size_t>(n);
            }
            return have;
        };
        while (!halted) {
            if (until && until->over()) halted = late = true;
            const auto p = fill(x, one), q = fill(y, other);
            if (!p) return std::unexpected(p.error());
            if (!q) return std::unexpected(q.error());
            if (std::string_view(one.data(), *p) != std::string_view(other.data(), *q)) return false;
            if (*p < one.size()) return true;
        }
        return true;                    // nobody asks any more
    }
    // X and Y are what A and B are, both of the same type and no folders.
    Got<bool> is_same(const struct stat &x, const struct stat &y, int then, const std::string &a, int now, const std::string &b) {
        if (is_untouched(x, y)) return true;
        if (x.st_size != y.st_size || x.st_mode != y.st_mode || x.st_uid != y.st_uid || x.st_gid != y.st_gid) return false;
        if (S_ISLNK(x.st_mode)) {
            const auto p = text_of_link(then, a), q = text_of_link(now, b);
            if (!p) return std::unexpected(p.error());
            if (!q) return std::unexpected(q.error());
            return *p == *q;
        }
        if (!same_time(x.st_mtim, y.st_mtim)) return false;
        if (!S_ISREG(x.st_mode)) return x.st_rdev == y.st_rdev;
        // Brought back earlier: same everything, new number.
        const Fd p(open_raw(then, a, O_PATH | O_NOFOLLOW)), q(open_raw(now, b, O_PATH | O_NOFOLLOW));
        if (!p || !q) return std::unexpected(errno);
        if (attributes_of(by_number(p)) != attributes_of(by_number(q))) return false;
        return same_bytes(then, a, now, b);
    }

    // What happened to one name. X and Y are what it was and what it is; one of them is there.
    unsigned judge(const std::string &rel, const struct stat *x, const struct stat *y, int then, const std::string &a, int now, const std::string &b) {
        auto is_folder = [](const struct stat *s) { return S_ISDIR(s->st_mode); };
        if ((!x || S_ISSOCK(x->st_mode)) && (!y || S_ISSOCK(y->st_mode))) return 0;     // a socket holds nothing; one that took a file's or folder's place gives way
        if (y && ((is_folder(y) && (y->st_dev != disk || (y->st_ino == 256 && !rel.empty()))) || (!rel.empty() && mounted.contains(rel)))) return KEPT;
        const bool untouched = x && y && is_untouched(*x, *y);
        // What another user made or changed stays: it could be deleted or replaced here, and never brought back.
        if (me && y && y->st_uid != me && !untouched && !(x && is_folder(x) && is_folder(y))) return FOREIGN;
        if (!x) return ADDED;
        if (x->st_ino == 2 && is_folder(x)) return 0;       // the empty stand-in for a subvolume that was here
        const bool same_type = y && (x->st_mode & S_IFMT) == (y->st_mode & S_IFMT);
        if (me && x->st_uid != me && (!same_type || !(is_folder(x) || untouched))) return FOREIGN;
        const unsigned inside = is_folder(x) ? INSIDE : 0U;
        if (!y) return DELETED | inside;
        if (!same_type) return CHANGED | inside;
        if (inside) return (x->st_mode != y->st_mode || x->st_uid != y->st_uid || x->st_gid != y->st_gid ? CHANGED : 0U) | INSIDE | BOTH;
        const auto same = is_same(*x, *y, then, a, now, b);
        if (same) return !*same ? CHANGED : x->st_nlink > 1 && S_ISREG(x->st_mode) ? LINKED : 0U;
        if (is_denied(same.error())) return FOREIGN;
        if (!is_gone(same.error())) fail(same.error());
        return 0;                                           // whether that was the checkpoint is looked at in the end
    }

    void look_at(Folder &folder, const Open &names, std::size_t part) {
        std::vector<Found> found;
        std::vector<Task> more;
        const std::size_t from = part * part_size, to = std::min(names.names.size(), from + part_size);
        for (std::size_t i = from; i < to && !halted; ++i) {
            const auto &[name, then, now] = names.names[i];
            const auto x = then ? look(names.then.get(), name) : std::nullopt, y = now ? look(names.now.get(), name) : std::nullopt;
            if (!x || !y) {
                const Errno code = !x ? x.error() : y.error();
                if (!is_denied(code)) return fail(code);
                long last = folder.denied;
                while (last < static_cast<long>(i) && !folder.denied.compare_exchange_weak(last, static_cast<long>(i))) {}
                continue;
            }
            if (!*x && !*y) continue;                       // it went while we were looking
            const std::string rel = folder.rel.empty() ? name : folder.rel + "/" + name;
            const unsigned kinds = judge(rel, *x ? &**x : nullptr, *y ? &**y : nullptr, names.then.get(), name, names.now.get(), name);
            if (!kinds) continue;
            std::unique_ptr<Folder> inside;
            if (kinds & INSIDE) {
                inside = std::make_unique<Folder>(rel, (kinds & BOTH) != 0);
                more.push_back({.folder = inside.get()});
            }
            found.push_back({name, i, kinds & ~(INSIDE | BOTH), std::move(inside), kinds & LINKED ? std::make_unique<std::pair<ino_t, struct stat>>((*x)->st_ino, **y) : nullptr});
        }
        looked += to - from;
        folder.parts.at(part) = std::move(found);
        add(std::move(more));
    }

    void work(Task task) {
        Folder &folder = *task.folder;
        if (task.open) return look_at(folder, *task.open, task.part);
        auto names = std::make_shared<Open>();
        // The top by its number: "." in it would ask for the right to enter as well.
        auto open_in = [&](const Fd &top) -> Got<Fd> {
            if (!folder.rel.empty()) return open_inside(top.get(), folder.rel, O_RDONLY | O_DIRECTORY);
            Fd fd(open_raw(AT_FDCWD, by_number(top), O_RDONLY | O_DIRECTORY));
            return fd ? Got<Fd>(std::move(fd)) : std::unexpected(errno);
        };
        auto then = open_in(then_top);
        auto a = then ? names_in(*then) : std::unexpected(then.error());
        if (!a) {
            if (is_denied(a.error())) folder.foreign = true;
            else if (!is_gone(a.error())) fail(a.error());
            return;
        }
        names->then = std::move(*then);
        std::vector<std::string> b;
        if (folder.both) {
            auto now = open_in(now_top);
            auto found = now ? names_in(*now) : std::unexpected(now.error());
            if (found) b = std::move(*found), names->now = std::move(*now);
            else if (is_denied(found.error())) { folder.foreign = true; return; }
            else if (is_gone(found.error()) || found.error() == ENOTDIR || found.error() == ELOOP) folder.deleted = true;     // it went while we were looking, so all of it comes back
            else return fail(found.error());
        }
        std::ranges::sort(*a, comes_before);
        std::ranges::sort(b, comes_before);
        names->names.reserve(std::max(a->size(), b.size()));
        for (std::size_t i = 0, j = 0; i < a->size() || j < b.size();) {
            const auto order = i == a->size() ? std::strong_ordering::greater : j == b.size() ? std::strong_ordering::less : order_of((*a)[i], b[j]);
            names->names.push_back({order <= 0 ? std::move((*a)[i]) : std::move(b[j]), order <= 0, order >= 0});
            i += order <= 0;
            j += order >= 0;
        }
        const std::size_t parts = (names->names.size() + part_size - 1) / part_size;
        folder.parts.resize(parts);
        if (parts == 1) return look_at(folder, *names, 0);
        std::vector<Task> more;
        for (std::size_t i = 0; i < parts; ++i) more.push_back({.folder = &folder, .open = names, .part = i});
        add(std::move(more));
    }

    // One task, if there is one. False when there is nothing more to do at all.
    bool step(bool wait) {
        std::unique_lock hold(lock);
        if (wait) wake.wait(hold, [&] { return halted || !tasks.empty() || !open; });
        if (halted || tasks.empty()) return false;
        Task task = std::move(tasks.back());
        tasks.pop_back();
        hold.unlock();
        try { work(std::move(task)); } catch (...) { fail(ENOMEM); }
        hold.lock();
        if (!--open) wake.notify_all(), ended.notify_all();
        return !halted && open;
    }

    void run() {
        const auto from = std::chrono::steady_clock::now();
        // Most folders are done before a second thread would have started.
        for (int i = 0; i < 100; ++i) if (!step(false)) break;
        if (halted || !open) return;
        const unsigned many = what.threads ? what.threads : std::clamp(std::thread::hardware_concurrency(), 1U, 8U);
        std::vector<std::jthread> threads;
        try {
            for (unsigned i = 0; i < many; ++i) threads.emplace_back([this] { while (step(true)) {} });
        } catch (const std::system_error &) {}          // no more of them allowed: those that are there do it
        if (threads.empty()) while (step(true)) {}
        std::unique_lock hold(lock);
        while (open && !halted) {
            ended.wait_for(hold, std::chrono::milliseconds(50));
            if ((until && until->over()) || is_stopped()) {
                halted = late = true;
                wake.notify_all();
            } else if (what.seen && std::chrono::steady_clock::now() - from > std::chrono::milliseconds(100)) {
                hold.unlock();
                what.seen(looked);
                hold.lock();
            }
        }
    }

    static void put(Diff &out, unsigned kinds, const std::string &rel) {
        if (kinds & CHANGED) out.changed.push_back(rel);
        if (kinds & DELETED) out.deleted.push_back(rel);
        if (kinds & ADDED) out.added.push_back(rel);
        if (kinds & KEPT) out.kept.push_back(rel);
        if (kinds & FOREIGN) out.foreign.push_back(rel);
    }
    // In the order of names, a folder before what is in it.
    static void put(Diff &out, const Folder &folder) {
        if (folder.deleted) out.deleted.push_back(folder.rel);
        const long denied = folder.denied;
        if (folder.foreign || denied >= 0) out.foreign.push_back(folder.rel);
        for (const auto &part : folder.parts)
            for (const Found &found : part) {
                if (static_cast<long>(found.place) <= denied) continue;
                const std::string rel = folder.rel.empty() ? found.name : folder.rel + "/" + found.name;
                put(out, found.kinds, rel);
                if (found.linked) out.links.try_emplace(found.linked->first, rel, found.linked->second);
                if (found.inside) put(out, *found.inside);
            }
    }
public:
    explicit Walk(const Compare &from) : what(from), mounted(mounts_in(from.now)), until(from.time ? std::optional(Deadline(*from.time)) : std::nullopt) {}

    std::expected<Diff, Wrong> diff() {
        const auto x = look(what.then), y = look(what.now);
        if (!x || !y) return std::unexpected(Wrong{Wrong::failed, !x ? x.error() : y.error()});
        if (!*x && !(what.absent && *y)) return std::unexpected(Wrong{Wrong::not_there});
        // The disk of the nearest place that is there.
        std::string place = what.now;
        for (auto s = y; s; s = look(place)) {
            if (*s) { disk = (*s)->st_dev; break; }
            const std::string next(above(place));
            if (next == place || next.empty()) return std::unexpected(Wrong{Wrong::failed, ENOENT});
            place = next;
        }
        Diff out;
        const unsigned kinds = judge("", *x ? &**x : nullptr, *y ? &**y : nullptr, AT_FDCWD, what.then, AT_FDCWD, what.now);
        put(out, kinds, "");
        if (kinds & INSIDE && !wrong) {
            then_top = Fd(open_raw(AT_FDCWD, what.then, O_PATH | O_DIRECTORY | O_NOFOLLOW));
            if (!then_top) return std::unexpected(Wrong{errno == ENOENT ? Wrong::disappeared : Wrong::failed, errno});
            Folder top{"", (kinds & BOTH) != 0};
            if (top.both && !(now_top = Fd(open_raw(AT_FDCWD, what.now, O_PATH | O_DIRECTORY | O_NOFOLLOW)))) return std::unexpected(Wrong{Wrong::failed, errno});
            add([&] { std::vector<Task> first; first.push_back({.folder = &top}); return first; }());
            run();
            if (!wrong) put(out, top);
        }
        // A checkpoint goes all at once. Had it gone meanwhile, what was not read from it would look added since.
        if (*x) {
            const auto still = look(what.then);
            if (still && !*still) return std::unexpected(Wrong{Wrong::disappeared});
        }
        if (wrong) return std::unexpected(Wrong{Wrong::failed, wrong});
        out.complete = !late;
        if (what.seen) what.seen(0);
        return out;
    }
};

}

std::expected<Diff, Wrong> compare(const Compare &what) { return Walk(what).diff(); }

}
