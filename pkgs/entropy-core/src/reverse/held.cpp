// Author: etonedemid
#include "held.hpp"
#include "programs.hpp"
#include <ranges>

namespace command {

// -- what one side has and the other has not
namespace {
using Span = std::pair<std::uint64_t, std::uint64_t>;
// The ranges of one stored thing, without overlaps.
void join(std::span<const Range> from, std::vector<Span> &out) {
    out.clear();
    for (const Range &r : from) {
        if (r.from >= r.to) continue;
        if (!out.empty() && r.from <= out.back().second) out.back().second = std::max(out.back().second, r.to);
        else out.emplace_back(r.from, r.to);
    }
}
}

std::vector<Loose> loose(std::vector<Range> &then, std::vector<Range> &now) {
    const auto in_order = [](const Range &a, const Range &b) { return std::tie(a.disk, a.from) < std::tie(b.disk, b.from); };
    std::ranges::sort(then, in_order);
    std::ranges::sort(now, in_order);
    std::vector<Loose> out;
    std::vector<Span> had, has;
    const auto disk_of = [](const Range &r) { return r.disk; };
    std::size_t done = 0;
    for (std::span<const Range> a = then, b = now; !a.empty();) {
        const std::uint64_t disk = a.front().disk;
        b = b.subspan(static_cast<std::size_t>(std::ranges::lower_bound(b, disk, {}, disk_of) - b.begin()));
        const auto mine = a.first(static_cast<std::size_t>(std::ranges::upper_bound(a, disk, {}, disk_of) - a.begin()));
        const auto theirs = b.first(static_cast<std::size_t>(std::ranges::upper_bound(b, disk, {}, disk_of) - b.begin()));
        a = a.subspan(mine.size());
        join(mine, had);
        join(theirs, has);
        Loose one{.disk = disk, .first = done, .count = mine.size()};
        done += mine.size();
        auto cover = has.begin();
        for (auto [at, to] : had) {
            while (at < to) {
                while (cover != has.end() && cover->second <= at) ++cover;
                const std::uint64_t free = cover == has.end() ? to : std::min(to, std::max(at, cover->first));
                one.bytes += free - at;
                at = cover == has.end() ? to : std::max(free, std::min(to, cover->second));
            }
        }
        if (one.bytes) out.push_back(one);
    }
    return out;
}

void Stream::take(std::string_view text) {
    constexpr std::string_view magic("btrfs-stream\0", 13);
    constexpr std::size_t start = magic.size() + 4, head = 10, most = 64U << 20U;
    rest += text;
    std::string_view left = rest;
    const auto number_in = [](std::string_view from, std::size_t bytes) {
        std::uint64_t out = 0;
        for (std::size_t i = bytes; i--;) out = out << 8U | static_cast<unsigned char>(from.at(i));
        return out;
    };
    if (!begun && !broken && left.size() >= start) {
        broken = !left.starts_with(magic);
        begun = true;
        left.remove_prefix(start);
    }
    while (begun && !broken && left.size() >= head) {
        const std::uint64_t size = number_in(left, 4), what = number_in(left.substr(4), 2);
        if (size > most) broken = true;
        if (broken || left.size() - head < size) break;
        // UPDATE_EXTENT: a list of (kind, length, value); 4 is how much it is.
        for (std::string_view body = what == 22 ? left.substr(head, size) : std::string_view(); body.size() >= 4;) {
            const std::uint64_t kind = number_in(body, 2), length = number_in(body.substr(2), 2);
            body.remove_prefix(4);
            if (body.size() < length) break;
            if (kind == 4 && length == 8) total += std::min(number_in(body, 8), UINT64_MAX - total);
            body.remove_prefix(length);
        }
        left.remove_prefix(head + size);
    }
    if (broken) rest.clear();
    else rest.erase(0, rest.size() - left.size());
}

// -- one checkpoint and the one after it
namespace {

constexpr long most_held = 40'000'000'000'000;           // 100,000 of them still add up
constexpr std::size_t most_ranges = 6'000'000;          // some 250 MB; what has more is left to btrfs send

struct Side {
    Fd folder;
    std::uint64_t tree = 0;
    btrfs_ioctl_get_subvol_info_args info{};
    static Got<Side> of(const std::string &path) {
        Side out;
        out.folder = Fd(open_raw(AT_FDCWD, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW));
        if (!out.folder) return std::unexpected(errno);
        auto info = about(out.folder);
        if (!info) return std::unexpected(info.error());
        out.info = *info;
        out.tree = info->treeid;
        return out;
    }
};
using Id = std::array<std::uint8_t, BTRFS_UUID_SIZE>;
Id id_of(std::span<const std::uint8_t, BTRFS_UUID_SIZE> from) {
    Id out{};
    std::ranges::copy(from, out.begin());
    return out;
}

// Compares two states of one home without a look at any file. The disk notes in each file when it was last touched, and passes over
// whole branches of its lists that nobody wrote since: so those come quickly. What is gone is found by the names that its folder lost.
class Comparison {
    const Side &then, &now;
    const Deadline &deadline;
    std::uint64_t since;
    std::vector<Range> had, has;
    std::uint64_t small = 0;                            // files so small that they stand in the lists themselves

    static Key inode(std::uint64_t object) { return {object, BTRFS_INODE_ITEM_KEY, 0}; }
    static Key first(std::uint64_t object, std::uint8_t type) { return {object, type, 0}; }
    static Key last(std::uint64_t object, std::uint8_t type) { return {object, type, UINT64_MAX}; }

    static bool is_stored(const Piece &p) { return p.type == BTRFS_FILE_EXTENT_REG && p.disk && p.length; }

    // The files and folders that were touched since: made before, or since then.
    struct Touched {
        std::vector<std::uint64_t> old, folders;
    };
    Got<Touched> touched() {
        Touched out;
        std::uint64_t current = 0;
        Reader changed(now.folder, now.tree, deadline, 1U << 20U, since);
        auto done = changed.each({BTRFS_FIRST_FREE_OBJECTID, 0, 0}, last(BTRFS_LAST_FREE_OBJECTID, UINT8_MAX), [&](const Item &item) {
            if (item.key.type == BTRFS_INODE_ITEM_KEY) {
                current = 0;
                const auto what = inode_in(item.data);
                if (!what || what->touched < since) return true;
                if (what->made <= since) out.old.push_back(item.key.object);
                if (what->made <= since && S_ISDIR(what->mode)) out.folders.push_back(item.key.object);
                if (what->made > since && S_ISREG(what->mode)) current = item.key.object;
            } else if (item.key.type == BTRFS_EXTENT_DATA_KEY && item.key.object == current) {
                // A new file has nothing but what was written since. It may share what an old one held.
                if (const auto p = piece_in(item.data); p && is_stored(*p)) has.push_back({p->disk, p->from, p->from + p->length});
            }
            return has.size() < most_ranges;
        });
        if (!done) return std::unexpected(done.error());
        if (!*done) return std::unexpected(EFBIG);
        return out;
    }

    // What was in FOLDERS and has left them; then, of those that are nowhere any more, what was in them.
    Got<std::vector<std::uint64_t>> gone(const std::vector<std::uint64_t> &folders) {
        std::vector<Member> left, here;
        Reader old(then.folder, then.tree, deadline), young(now.folder, now.tree, deadline);
        const auto names = [](Reader &in, std::uint64_t folder, std::vector<Member> &out) {
            return in.each(first(folder, BTRFS_DIR_INDEX_KEY), last(folder, BTRFS_DIR_INDEX_KEY), [&](const Item &item) {
                if (const auto c = member_in(item.data)) out.push_back(*c);
                return out.size() < most_ranges;
            });
        };
        for (std::uint64_t folder : folders) {
            std::vector<Member> before;
            here.clear();
            for (auto done : {names(old, folder, before), names(young, folder, here)}) {
                if (!done) return std::unexpected(done.error());
                if (!*done) return std::unexpected(EFBIG);
            }
            std::ranges::sort(here, {}, &Member::object);
            for (const Member &c : before) if (!std::ranges::binary_search(here, c.object, {}, &Member::object)) left.push_back(c);
        }
        std::vector<std::uint64_t> out;
        while (!left.empty()) {
            std::ranges::sort(left, {}, &Member::object);
            left.erase(std::ranges::unique(left, {}, &Member::object).begin(), left.end());
            std::vector<Member> inside;
            for (const Member &c : left) {
                const auto still = young.seek(inode(c.object));
                if (!still) return std::unexpected(still.error());
                if (*still && (*still)->key == inode(c.object)) continue;       // it only went somewhere else, and was touched by that
                out.push_back(c.object);
                if (!c.folder) continue;
                auto done = names(old, c.object, inside);
                if (!done) return std::unexpected(done.error());
                if (!*done || out.size() > most_ranges) return std::unexpected(EFBIG);
            }
            left = std::move(inside);
        }
        // Two names of one file may have gone at two depths.
        std::ranges::sort(out);
        out.erase(std::ranges::unique(out).begin(), out.end());
        return out;
    }

    // What the file OBJECT had, and where it is still there also what it has.
    Got<bool> file(Reader &old, Reader &young, std::uint64_t object, bool still) {
        std::optional<Inode> what;
        std::vector<std::byte> inside;                  // of a small file
        std::uint64_t whole_inside = 0;
        const auto start = old.seek(inode(object));
        if (!start) return std::unexpected(start.error());
        if (*start && (*start)->key == inode(object)) what = inode_in((*start)->data);
        if (!what || !S_ISREG(what->mode)) return true;
        auto done = old.each(first(object, BTRFS_EXTENT_DATA_KEY), last(object, BTRFS_EXTENT_DATA_KEY), [&](const Item &item) {
            const auto p = piece_in(item.data);
            if (!p || item.key.offset >= what->size) return true;
            const std::uint64_t length = std::min(p->length, what->size - item.key.offset);
            if (p->type == BTRFS_FILE_EXTENT_INLINE) inside.assign(item.data.begin(), item.data.end()), whole_inside = length;
            else if (is_stored(*p)) had.push_back({p->disk, p->from, p->from + length});
            return had.size() < most_ranges;
        });
        if (done && *done && still) done = young.each(first(object, BTRFS_EXTENT_DATA_KEY), last(object, BTRFS_EXTENT_DATA_KEY), [&](const Item &item) {
            const auto p = piece_in(item.data);
            if (p && is_stored(*p)) has.push_back({p->disk, p->from, p->from + p->length});
            if (p && p->type == BTRFS_FILE_EXTENT_INLINE && std::ranges::equal(inside, item.data)) whole_inside = 0;
            return has.size() < most_ranges;
        });
        if (!done) return std::unexpected(done.error());
        if (!*done) return std::unexpected(EFBIG);
        small += whole_inside;
        return true;
    }
public:
    Comparison(const Side &older, const Side &newer, const Deadline &until) : then(older), now(newer), deadline(until), since(older.info.otransid) {}

    // NEWER came from the same home as OLDER, later, and nobody wrote into OLDER.
    static bool is_possible(const Side &older, const Side &newer) {
        const Id none{}, from = id_of(older.info.parent_uuid);
        const bool same = from != none && (from == id_of(newer.info.uuid) || from == id_of(newer.info.parent_uuid));
        return same && older.info.otransid && older.info.ctransid <= older.info.otransid && older.info.flags & BTRFS_ROOT_SUBVOL_RDONLY &&
               (from == id_of(newer.info.uuid) || newer.info.otransid >= older.info.otransid);
    }

    Got<Compared> run() {
        auto files = touched();
        if (!files) return std::unexpected(files.error());
        auto lost = gone(files->folders);
        if (!lost) return std::unexpected(lost.error());
        Reader old(then.folder, then.tree, deadline), young(now.folder, now.tree, deadline);
        for (std::uint64_t object : files->old) if (auto done = file(old, young, object, true); !done) return std::unexpected(done.error());
        for (std::uint64_t object : *lost) if (auto done = file(old, young, object, false); !done) return std::unexpected(done.error());
        Compared out{.small = small, .had = std::move(had), .rest = {}};
        out.rest = loose(out.had, has);
        std::ranges::sort(out.rest, std::greater(), &Loose::bytes);
        return out;
    }
};

}

Got<Compared> compared(const std::string &older, const std::string &newer, const Deadline &deadline) {
    auto then = Side::of(older), now = Side::of(newer);
    if (!then || !now) return std::unexpected(then ? now.error() : then.error());
    if (!Comparison::is_possible(*then, *now)) return std::unexpected(ESTALE);
    return Comparison(*then, *now, deadline).run();
}

std::uint64_t Compared::most() const { return std::ranges::fold_left(rest | std::views::transform(&Loose::bytes), small, std::plus()); }
std::uint64_t Compared::least() const { return std::ranges::fold_left(rest | std::views::filter(&Loose::sure) | std::views::transform(&Loose::bytes), small, std::plus()); }

namespace {
// Every file of the subvolume TREE that has something of what is stored at DISK, and where in the file. As it is at this moment, with
// what is still on its way to the disk's lists. (The count beside what is stored is not: it is as of the disk's last commit.)
Got<std::vector<Key>> users_of(const Fd &on, std::uint64_t disk, std::uint64_t tree) {
    constexpr std::size_t head = 2, each = 3;           // four short numbers, then three for every name
    std::vector<std::uint64_t> room(1U << 13U);
    std::array<std::uint32_t, 4> said{};                // room left, room missing, numbers, numbers missing
    for (;; room.assign(room.size() * 16, 0)) {
        btrfs_ioctl_logical_ino_args ask{};
        ask.logical = disk;
        ask.size = room.size() * sizeof(std::uint64_t);
        ask.flags = BTRFS_LOGICAL_INO_ARGS_IGNORE_OFFSET;
        ask.inodes = std::bit_cast<std::uint64_t>(room.data());
        if (::ioctl(on.get(), BTRFS_IOC_LOGICAL_INO_V2, &ask)) return std::unexpected(errno);
        said = std::bit_cast<std::array<std::uint32_t, 4>>(std::array{room.at(0), room.at(1)});
        if (!said[3]) break;
        if (room.size() >= 1U << 21U) return std::unexpected(EOVERFLOW);        // 16 MB is all the kernel gives
    }
    if (said[2] > room.size() - head) return std::unexpected(EUCLEAN);
    std::vector<Key> out;
    for (auto left = std::span(room).subspan(head, said[2]); left.size() >= each; left = left.subspan(each))
        if (left[2] == tree) out.push_back({left[0], BTRFS_EXTENT_DATA_KEY, left[1]});
    return out;
}
}

Got<bool> settle(const std::string &newer, Compared &found, std::size_t how_many, std::uint64_t spare, const Deadline &deadline) {
    const auto now = Side::of(newer);
    if (!now) return std::unexpected(now.error());
    Reader young(now->folder, now->tree, deadline, 1U << 12U);
    std::vector<Range> mine, theirs;
    std::uint64_t left_over = std::ranges::fold_left(found.rest | std::views::drop(found.looked) | std::views::transform(&Loose::bytes), std::uint64_t(), std::plus());
    for (; how_many && left_over > spare && found.looked < found.rest.size(); --how_many, ++found.looked) {
        if (deadline.over()) return std::unexpected(ETIMEDOUT);
        Loose &one = found.rest.at(found.looked);
        left_over -= one.bytes;
        const auto users = users_of(now->folder, one.disk, now->tree);
        if (!users && users.error() != EOVERFLOW) return std::unexpected(users.error());
        if (!users) continue;                           // a disk of a machine in a hundred thousand pieces: it stays uncertain
        theirs.clear();
        for (const Key &user : *users) {
            const auto piece = young.seek(user);
            if (!piece) return std::unexpected(piece.error());
            const auto p = *piece && (*piece)->key == user ? piece_in((*piece)->data) : std::nullopt;
            if (!p || p->disk != one.disk) break;
            theirs.push_back({.disk = p->disk, .from = p->from, .to = p->from + p->length});
        }
        if (theirs.size() != users->size()) continue;   // somebody writes there right now: it stays uncertain too
        const auto had = std::span(found.had).subspan(one.first, one.count);
        mine.assign(had.begin(), had.end());
        const auto left = loose(mine, theirs);
        one.bytes = left.empty() ? 0 : std::min(one.bytes, left.front().bytes);
        one.sure = true;
    }
    return true;
}

std::optional<std::uint64_t> sent(const std::string &older, const std::string &newer, const Deadline &deadline) {
    Stream stream;
    const auto left = std::chrono::ceil<std::chrono::seconds>(std::chrono::milliseconds(deadline.left()));
    const Heard heard = ask({"btrfs", "-q", "send", "--no-data", "-p", newer, older}, left, 1UZ << 20U, [&](std::string_view text) { stream.take(text); });
    return heard.code ? std::nullopt : stream.bytes();
}

// -- the file
Holds holds_in(const Json &all) {
    Holds out;
    const Json &home = all["home"];
    if (!home.is_object()) return out;
    for (std::size_t i = 0; i < home.items.size(); ++i) {
        const auto name = number<unsigned long>(home.keys.at(i));
        const Json &one = home.items.at(i);
        const Json *bytes = one.is_object() ? one.find("bytes") : nullptr;
        if (!name || !bytes || !bytes->is_int() || bytes->integer() < 0 || bytes->integer() > most_held) continue;
        Hold h{.bytes = bytes->integer(), .most = bytes->integer()};
        const Json *next = one.find("next"), *to = one.find("to"), *most = one.find("most");
        if (next && next->is_int() && next->integer() > 0) h.next = static_cast<unsigned long>(next->integer());
        if (to && to->is_int() && to->integer() >= 0 && most && most->is_int() && most->integer() > h.bytes && most->integer() <= most_held)
            h.next = static_cast<unsigned long>(to->integer()), h.most = most->integer();
        out.emplace(*name, h);
    }
    return out;
}

std::string json_text_of(const Holds &holds, long when) {
    std::string out;
    for (const auto &[name, h] : holds) {
        out += (out.empty() ? "\"" : ", \"") + std::to_string(name) + "\": {\"next\": " + std::to_string(h.most == h.bytes ? h.next : 0) + ", \"bytes\": " + (h.known ? std::to_string(h.bytes) : "null");
        if (h.most != h.bytes) out += ", \"to\": " + std::to_string(h.next) + ", \"most\": " + std::to_string(h.most);
        out += "}";
    }
    return "{\"home\": {" + out + "}, \"updated\": " + std::to_string(when) + "}";
}

// -- the run
namespace {

std::string held_path() { return variable("ENTROPY_HELD").value_or("/var/lib/entropy/checkpoints/held.json"); }
constexpr std::string_view for_space = " GiB";
constexpr std::size_t small_looks = 50'000;             // half a second, some seconds where every one is a piece of a much changed file
constexpr std::uint64_t small_change = 16U << 20U;      // so much of a checkpoint may stay uncertain while nothing depends on it

Or<> of_btrfs(std::vector<std::string> words) {
    words.insert(words.begin(), {"btrfs", "-q", "subvolume"});
    const Heard heard = ask(words, std::chrono::seconds(300));
    if (heard.code) return stop(heard.unheard || trim(heard.err).empty() ? "btrfs: " + heard.err : last_line(heard.err));
    return {};
}

}

std::vector<Dropped> excess(const std::vector<Point> &points, const std::function<long(const Point &)> &size) {
    const Limits lim = limits();
    const double now = command::now(), day = 86400;
    auto older = [&](const Point &p, double seconds) { return static_cast<double>(p.time) < now - seconds; };
    std::vector<const Point *> home, system, kept, safe;
    for (const Point &p : points) if (!p.foreign) (p.scope == "home" ? home : system).push_back(&p);
    auto first_three = [&](const std::vector<const Point *> &from, auto which) {
        for (std::size_t n = 0; const Point *p : from) if (n < 3 && which(*p)) safe.push_back(p), ++n;
    };
    auto is_safe = [&](const Point *p) { return std::ranges::find(safe, p) != safe.end(); };
    first_three(home, [](const Point &p) { return p.kind == "agent"; });
    first_three(home, [&](const Point &p) { return p.kind == "undo" && static_cast<double>(p.time) > now - day; });
    for (const Point *p : home) if (p->pinned) safe.push_back(p);
    std::vector<Dropped> out;
    for (const Point *p : home) {
        if (p->kind == "temp") { if (older(*p, 3600)) out.push_back({p, "left over"}); }
        else if (is_safe(p)) kept.push_back(p);
        else if (older(*p, static_cast<double>(lim.home_days) * day)) out.push_back({p, "older than " + std::to_string(lim.home_days) + " days"});
        else if (kept.size() >= static_cast<std::size_t>(lim.home_count)) out.push_back({p, "more than " + std::to_string(lim.home_count)});
        else kept.push_back(p);
    }
    long total = 0;
    for (const Point *p : kept) total += size(*p);
    for (auto it = kept.rbegin(); it != kept.rend() && total > lim.home_gib << 30; ++it)
        if (!is_safe(*it)) total -= size(**it), out.push_back({*it, "over " + std::to_string(lim.home_gib) + std::string(for_space)});
    for (const Point *p : system) if (p->kind == "temp" && older(*p, 3600)) out.push_back({p, "left over"});
    // Many small installations must not push out the way back from the last upgrades.
    safe.clear();
    first_three(system, [](const Point &p) { return p.kind == "update"; });
    std::erase_if(system, [](const Point *p) { return p->pinned || p->kind == "temp"; });
    for (std::size_t i = static_cast<std::size_t>(lim.system_count); i < system.size(); ++i)
        if (!is_safe(system[i])) out.push_back({system[i], "more than " + std::to_string(lim.system_count)});
    return out;
}
bool is_for_space(const Dropped &d) { return d.why.ends_with(for_space); }

Measuring::Measuring() : holds(holds_in(object_in(held_path()))) {}

long Measuring::total(const std::vector<Point> &points) const {
    long sum = 0;
    for (const Point &p : points) if (p.scope == "home") if (auto it = holds.find(p.number); it != holds.end()) sum += it->second.bytes;
    return sum;
}

void Measuring::note(const Pair &pair) {
    const auto [least, most] = std::pair(pair.found->least(), pair.found->most());
    holds.insert_or_assign(pair.then->number, Hold{.next = pair.next ? pair.next->number : 0, .bytes = static_cast<long>(least), .most = static_cast<long>(most)});
}

bool Measuring::compare(Pair &pair, const Deadline &deadline) {
    auto found = compared(root_of(*pair.then), pair.next ? root_of(*pair.next) : *base("home"), deadline);
    if (!found || found->most() > static_cast<std::uint64_t>(most_held)) return false;
    pair.found = std::move(*found);
    return true;
}

bool Measuring::look(Pair &pair, std::size_t how_many, std::uint64_t spare, const Deadline &deadline) {
    if (!settle(pair.next ? root_of(*pair.next) : *base("home"), *pair.found, how_many, spare, deadline)) return false;
    note(pair);
    if (const Hold &h = holds.at(pair.then->number); h.bytes == h.most) pair.found.reset();
    return true;
}

void Measuring::send(Pair &pair, const Deadline &deadline, Say &say) {
    pair.given_up = true;               // whatever comes out of this is the last word of this run
    Hold hold{.next = pair.next ? pair.next->number : 0};
    std::optional<std::uint64_t> bytes;
    if (!deadline.over()) {
        const std::string home = *base("home"), now = folder_of("home") + "/.now";
        Or<> made;
        if (!pair.next) made = of_btrfs({"snapshot", "-r", home, now});
        if (!made) say.warn("the space the checkpoints take could not be measured: " + made.error().text);
        else bytes = sent(root_of(*pair.then), pair.next ? root_of(*pair.next) : now, deadline);
        if (!pair.next && is_folder(now)) (void)of_btrfs({"delete", now});
    }
    const auto before = holds.find(pair.then->number);
    if (bytes && *bytes <= static_cast<std::uint64_t>(most_held)) hold.bytes = static_cast<long>(pair.found ? std::clamp(*bytes, pair.found->least(), pair.found->most()) : *bytes);
    else if (pair.found) return note(pair);
    else if (before != holds.end() && before->second.next == hold.next) return;
    else if (before != holds.end()) hold.bytes = before->second.bytes, hold.known = before->second.known;      // better an old number than none
    else hold.known = false;
    hold.most = hold.bytes;
    holds.insert_or_assign(pair.then->number, hold);
}

std::vector<Dropped> Measuring::excess(const std::vector<Point> &points, Say &say) {
    constexpr long time = 180'000;
    const Deadline deadline(std::chrono::milliseconds(std::clamp(number<long>(variable("ENTROPY_HELD_MS").value_or("")).value_or(time), 0L, time)));
    if (const std::string left = folder_of("home") + "/.now"; is_folder(left)) if (auto gone = of_btrfs({"delete", left}); !gone) say.warn("the space the checkpoints take could not be measured: " + gone.error().text);
    std::vector<Pair> pairs;
    for (const Point &p : points) if (p.scope == "home") pairs.push_back({.then = &p, .next = pairs.empty() ? nullptr : pairs.back().then});
    std::erase_if(holds, [&](const auto &one) { return std::ranges::none_of(pairs, [&](const Pair &p) { return p.then->number == one.first; }); });
    std::size_t kept = 0;
    for (Pair &pair : pairs | std::views::reverse) {
        const auto known = holds.find(pair.then->number);
        const bool done = known != holds.end() && known->second.known && (pair.next ? known->second.next == pair.next->number : !known->second.next && latest == pair.then->number);
        if (!done && !(compare(pair, deadline) && look(pair, small_looks, small_change, deadline))) send(pair, deadline, say);
        if (!pair.next) latest = pair.then->number;
        // Not all of them stay in memory. What is asked for once more is compared once more.
        if (pair.found && (kept += pair.found->had.size()) > most_ranges) pair.found.reset();
    }
    const auto by = [&](long Hold::*which) {
        return command::excess(points, [&](const Point &p) { auto it = holds.find(p.number); return it == holds.end() ? 0 : it->second.*which; });
    };
    const auto same = [](const std::vector<Dropped> &a, const std::vector<Dropped> &b) { return std::ranges::equal(a, b, {}, &Dropped::point, &Dropped::point); };
    std::vector<Dropped> out;
    // A checkpoint goes for the space only when what all of them hold for certain is over the limit. While that is less than what they can
    // hold, and the difference decides, the most uncertain one is looked at more closely: for good, or, when it is only against the home as
    // it is now, as far as it takes. What nobody can tell in time stays uncertain, and nothing goes for it.
    for (;;) {
        out = by(&Hold::most);
        if (std::ranges::none_of(out, is_for_space)) break;
        std::vector<Dropped> sure = by(&Hold::bytes);
        if (same(out, sure)) break;
        const auto open = [&](const Pair &p) { const Hold &h = holds.at(p.then->number); return p.given_up ? 0 : h.most - h.bytes; };
        const auto pair = std::ranges::max_element(pairs, {}, open);
        if (!open(*pair)) { out = std::move(sure); break; }
        const bool more = pair->found ? pair->found->looked < pair->found->rest.size() : compare(*pair, deadline);
        if (!more || !look(*pair, pair->next ? SIZE_MAX : small_looks, 0, deadline)) send(*pair, deadline, say);
    }
    const std::string path = held_path();
    if (auto made = make_folders(std::string(entropy::folder_of(path))); made && write_file(path, json_text_of(holds, static_cast<long>(now())))) ::chmod(path.c_str(), 0644);        // for everybody to read, whoever ran this
    return out;
}

}
