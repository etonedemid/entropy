// Author: etonedemid
#include "marks.hpp"
#include "held.hpp"
#include "places.hpp"
#include "programs.hpp"
#include <sys/file.h>
#include <linux/magic.h>
#include <sys/statvfs.h>
#include <sys/vfs.h>

namespace command {

std::string folder_of(const std::string &scope) { return joined_path(must(base(scope)), ".snapshots"); }
std::string root_of(const Point &p) { return folder_of(p.scope) + "/" + std::to_string(p.number) + "/snapshot"; }

Or<Point> make_point(const Wish &wish) {
    const std::string config(config_of(wish.scope)), folder = folder_of(wish.scope);
    std::string data = "entropy_kind=" + wish.kind;
    if (wish.path) data += ",entropy_path=" + percent(*wish.path);
    if (wish.pinned) data += ",entropy_pinned=yes";
    const Heard heard = ask({"snapper", "-c", config, "create", "--print-number", "--description", reason_of(wish.reason), "--userdata", data}, std::chrono::seconds(120));
    const std::string name(trim(heard.out));
    if (heard.code || name.empty() || name.size() > 15 || !std::ranges::all_of(name, is_digit)) {
        std::string words = last_line(heard.err);
        if (words.empty()) words = "it gave no number";
        while (words.ends_with('.')) words.pop_back();
        std::string hint;
        if (lower(words).contains("permission")) hint = "your user must be in the wheel group";
        else if (struct statvfs s{}; !::statvfs(must(base(wish.scope)).c_str(), &s) && s.f_bavail * s.f_frsize < 256UL << 20U)
            hint = "the disk is full: entropy reverse prune frees old checkpoints, or delete something large";
        return stop("could not make a checkpoint: " + words, hint);
    }
    auto p = point_of(text_of(folder + "/" + name + "/info.xml"), wish.scope, name);
    if (!p || p->id.empty()) p = Point{.id = wish.scope + ":" + name, .scope = wish.scope, .kind = wish.kind, .reason = reason_of(wish.reason), .path = wish.path,
                                       .time = static_cast<long>(now()), .number = number<unsigned long>(name).value_or(0), .pinned = wish.pinned};
    if (!is_folder(root_of(*p))) return stop("could not make a checkpoint: snapper made " + p->id + ", and it is not there", "sudo snapper -c " + config + " list   says more");
    return *std::move(p);
}

Or<> delete_point(const Point &p) {
    const std::string config(config_of(p.scope)), name = std::to_string(p.number);
    const Heard heard = ask({"snapper", "-c", config, "delete", name}, std::chrono::seconds(300));
    if (!heard.code || !is_folder(root_of(p))) return {};
    std::string words = last_line(heard.err);
    if (words.empty()) words = "snapper gave no reason";
    return stop("could not delete checkpoint " + p.id + ": " + words, "try again in a moment; sudo snapper -c " + config + " delete " + name + "   says more");
}

Or<Alone> Alone::take(const std::vector<std::string> &scopes) {
    Alone out;
    for (const std::string &scope : scopes) {
        if (base(scope).value_or("").empty()) continue;
        Fd fd(open_raw(AT_FDCWD, folder_of(scope), O_RDONLY | O_DIRECTORY));
        if (!fd) continue;                      // not ours to see: whatever needs it says so
        if (::flock(fd.get(), LOCK_EX | LOCK_NB)) return stop("something else is going back or cleaning up checkpoints right now", "wait until it is done, then run this again");
        out.held.push_back(std::move(fd));
    }
    return out;
}

namespace {
// snapper leaves the folder of the highest number behind when it deletes that one, so numbers never repeat.
void sweep() {
    for (const std::string scope : {"home", "system"}) {
        if (base(scope).value_or("").empty()) continue;
        const std::string folder = folder_of(scope);
        std::vector<unsigned long> numbers;
        for (const Entry &e : entries(folder)) if (e.name.size() <= 15 && std::ranges::all_of(e.name, is_digit)) numbers.push_back(number<unsigned long>(e.name).value_or(0));
        std::ranges::sort(numbers);
        if (!numbers.empty()) numbers.pop_back();
        for (unsigned long n : numbers) ::rmdir((folder + "/" + std::to_string(n)).c_str());        // not an empty one stays
    }
}
}

Or<std::vector<Point>> prune_points(bool dry, const std::function<void(const Point &, const std::string &)> &tell, Measuring *space, Say *say) {
    std::optional<Alone> held;
    if (!dry) {
        auto alone = Alone::take({"home", "system"});
        if (!alone) return std::unexpected(std::move(alone.error()));
        held.emplace(std::move(*alone));
    }
    std::vector<Point> gone;
    const bool root = ::geteuid() == 0;
    for (int i = 0; i < 5; ++i) {
        const std::vector<Point> all = read_points(true);
        bool again = false;
        for (const Dropped &one : space && say ? space->excess(all, *say) : excess(all)) {
            tell(*one.point, one.why);
            if (!dry) if (auto done = delete_point(*one.point); !done) return std::unexpected(std::move(done.error()));
            again = again || is_for_space(one);
            gone.push_back(*one.point);
        }
        if (root && !dry) sweep();
        if (dry || !root || !again) break;      // what one held may now be held by the one before it
    }
    return gone;
}

int tidy_system(Say &say) {
    constexpr std::array<std::string_view, 3> left_behind{".before", ".next", "-rewind"};
    struct statfs disk{};
    if (::statfs("/", &disk) || static_cast<unsigned long>(disk.f_type) != BTRFS_SUPER_MAGIC) return 0;
    bool found = is_folder("/var/lib/entropy/rehearsal");
    if (!found) {
        const Fd top(open_raw(AT_FDCWD, "/", O_RDONLY | O_DIRECTORY));
        const Deadline deadline(std::chrono::seconds(20));
        Reader subvolumes(top, BTRFS_ROOT_TREE_OBJECTID, deadline);
        const auto looked = subvolumes.each({}, {UINT64_MAX, UINT8_MAX, UINT64_MAX}, [&](const Item &item) {
            if (item.key.type != BTRFS_ROOT_REF_KEY || item.data.size() < sizeof(btrfs_root_ref)) return true;
            std::string name;
            for (std::byte b : item.data.subspan(sizeof(btrfs_root_ref))) name += std::to_integer<char>(b);
            found = std::ranges::any_of(left_behind, [&](std::string_view end) { return name.ends_with(end); });
            return !found;
        });
        found = found || !looked;           // not to be told: Python looks for itself
    }
    if (!found) return 0;
    (void)say.flush();
    return on_terminal({std::string(library) + "/entropy-py", "reverse", "tidy"});
}

void rehearse() {
    const auto all = read_points(true);
    (void)excess(all);
}

void tidy_up(Say &say) {
    try {
        const auto gone = prune_points(false, [](const Point &, const std::string &) {});
        if (!gone) say.warn("old checkpoints were not deleted: " + gone.error().text);
    } catch (const ToPython &) {}               // an odd file among them since a moment ago: the timer's, in Python
}

std::optional<std::string> resolved(const std::string &path) {
    struct Free { void operator()(char *p) const { ::free(p); } };
    std::string place = path, rest;
    for (;;) {
        const std::unique_ptr<char, Free> found(::realpath(place.c_str(), nullptr));
        if (found) return joined_path(std::string_view(found.get()), rest);
        // What is missing has no links in it, unless it is one that leads nowhere.
        if (errno != ENOENT || is_there(place) || place == "/") return std::nullopt;
        rest = rest.empty() ? std::string(last_name(place)) : std::string(last_name(place)) + "/" + rest;
        place = std::string(above(place));
        if (place.empty()) return std::nullopt;
    }
}

std::string scope_of(const std::string &path) {
    std::string best, best_base;
    for (const std::string scope : {"home", "system"}) {
        const std::string of = base(scope).value_or("");
        if (of.empty()) continue;
        if (absolute(of, "/") != of) hand_over();
        if ((path == of || is_under(path, of)) && (best.empty() || of.size() > best_base.size())) best = scope, best_base = of;
    }
    if (best.empty()) return best;
    std::string place = path;
    while (!is_there(place) && place != "/") place = std::string(above(place));
    if (!is_folder(place) || is_link(place)) place = std::string(above(place));
    const auto here = status(place), there = status(best_base);
    if (!here || !there) hand_over();
    return here->st_dev == there->st_dev ? best : "";
}

std::string short_name(const std::string &path) {
    const std::string own = home();
    return path == own || path.starts_with(own + "/") ? "~" + path.substr(own.size()) : path;
}

}
