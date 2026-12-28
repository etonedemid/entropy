// Author: etonedemid
#include "back.hpp"
#include "signals.hpp"
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <ranges>
#include <sys/sendfile.h>

namespace command {
namespace {

std::string words_for(Errno code) { return std::generic_category().message(code); }
bool is_denied(Errno code) { return code == EACCES || code == EPERM; }
bool is_full(Errno code) { return code == ENOSPC || code == EDQUOT; }

// FROM's bytes into the new file TO: the same blocks where that is possible.
Errno copy(const Fd &from, const Fd &to, off_t size) {
    int flags = 0;
    // A file without copy on write shares its data only with another of its kind.
    if (!::ioctl(from.get(), FS_IOC_GETFLAGS, &flags) && (flags &= FS_NOCOW_FL)) (void)::ioctl(to.get(), FS_IOC_SETFLAGS, &flags);
    if (!::ioctl(to.get(), FICLONE, from.get())) return 0;
    if (errno != EOPNOTSUPP && errno != EXDEV && errno != EINVAL && errno != ENOTTY) return errno;
    while (size > 0) {
        if (is_stopped()) return EINTR;
        const ssize_t n = ::sendfile(to.get(), from.get(), nullptr, static_cast<std::size_t>(std::min<off_t>(size, 1 << 26)));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return errno;
        if (n == 0) break;
        size -= n;
    }
    return 0;
}

// Every way out of a step takes the file along that has not found its place.
class Unplaced {
    int folder;
    const std::string &name;
    int flags;
    bool ours = true;
public:
    Unplaced(int in, const std::string &of, int how = 0) : folder(in), name(of), flags(how) {}
    ~Unplaced() { if (ours) ::unlinkat(folder, name.c_str(), flags); }
    Unplaced(const Unplaced &) = delete;
    Unplaced &operator=(const Unplaced &) = delete;
    void leave() { ours = false; }
};

}

Back::Back(std::string from, std::string to, std::string keep, const Diff &what, std::function<void(std::size_t, std::size_t)> hears)
    : kept(what.kept), diff(what), seen(std::move(hears)), mounted(mounts_in(to)), links(what.links) {
    auto root = [](std::string path) { Root out; out.above = above(path); out.name = last_name(path); out.path = std::move(path); return out; };
    then = root(std::move(from));
    now = root(std::move(to));
    saved = root(std::move(keep));
}

Errno Back::Root::open() {
    auto found = open_folder(above);
    if (!found) return found.error();
    folder = std::move(*found);
    return 0;
}

Got<Back::At> Back::at(const Root &root, const std::string &rel) {
    if (!root.folder) return std::unexpected(ENOENT);
    const std::size_t slash = rel.rfind('/');
    auto folder = open_inside(root.folder.get(), rel.empty() ? "." : slash == rel.npos ? root.name : root.name + "/" + rel.substr(0, slash), O_PATH | O_DIRECTORY);
    if (!folder) return std::unexpected(folder.error());
    return At{std::move(*folder), rel.empty() ? root.name : rel.substr(slash == rel.npos ? 0 : slash + 1)};
}
// Nothing where a folder on the way is missing, or is none.
Got<std::optional<struct stat>> Back::look_at(const Root &root, const std::string &rel) {
    const auto place = at(root, rel);
    if (place) return look(place->folder.get(), place->name);
    if (place.error() == ENOENT || is_blocked(place.error())) return std::nullopt;
    return std::unexpected(place.error());
}

Or<> Back::run() {
    struct Close { Back &back; ~Close() { back.close_again(); back.seen(0, 0); } } const close{*this};
    const auto there = look(then.path);
    Errno code = there ? 0 : there.error();
    was_there = there && *there;
    if (was_there) code = parents(then.path, now.path);
    // Not there is for each step to find: the folder above may be new, or the checkpoint gone.
    for (Root *root : {&then, &now, &saved}) if (!code) if (code = root->open(); code == ENOENT) code = 0;
    if (code) return stop("stopped after 0 of " + with_commas(diff.size()) + ": " + words_for(code));
    return all();
}

Or<> Back::all() {
    std::vector<const std::string *> first;
    first.reserve(diff.changed.size() + diff.deleted.size());
    for (const auto *names : {&diff.changed, &diff.deleted}) for (const std::string &rel : *names) first.push_back(&rel);
    std::ranges::stable_sort(first, [](const std::string *a, const std::string *b) { return comes_before(*a, *b); });
    for (const std::string *rel : first) if (auto went = each(*rel, &Back::bring); !went) return went;
    for (const std::string &rel : diff.added) if (auto went = each(rel, &Back::drop); !went) return went;
    if (dress_folders()) return {};
    return stop("the checkpoint disappeared after " + far(), "entropy reverse list   shows what is left");
}

std::string Back::far() const { return with_commas(done) + " of " + with_commas(diff.size()); }

Or<> Back::each(const std::string &rel, Step (Back::*step)(const std::string &)) {
    if (is_stopped()) return stop("stopped after " + far(), {}, 130);
    // Where a link or a file stands in place of a folder above, writing on would end up elsewhere.
    if (const auto place = at(now, rel); !place && is_blocked(place.error())) {
        failed.push_back({rel, "something that stayed is in the way"});
        return {};
    }
    auto went = (this->*step)(rel);
    if (!went && is_denied(went.error())) {
        const auto place = at(now, rel);
        if (place && open_up(place->folder, folder_of(rel))) went = (this->*step)(rel);
    }
    if (went) {
        done += *went;
        folders.emplace(rel.substr(0, rel.contains('/') ? rel.rfind('/') : 0));
        seen(done, diff.size());
        return {};
    }
    const Errno code = went.error();
    if (code == EINTR && is_stopped()) return stop("stopped after " + far(), {}, 130);
    if (is_full(code)) return stop("the disk is full, so this stopped after " + far() + ". " + (removed ? with_commas(removed) + " were deleted already" : "Nothing was deleted"),
                                   "free some space, then run the same command again");
    const auto still = look(then.path);
    if (still && !*still && !(diff.changed.empty() && diff.deleted.empty())) return stop("the checkpoint disappeared after " + far(), "entropy reverse list   shows what is left");
    failed.push_back({rel, is_blocked(code) ? "something that stayed is in the way" : words_for(code)});
    return {};
}

// Children first: making a file in a folder changes the folder's own time, and in one that is closed again nothing can be reached.
// False when the checkpoint went before they had their own back.
bool Back::dress_folders() {
    bool all = true;
    std::set<std::string> paths;
    for (const std::string &rel : folders) paths.insert(path_of(rel));
    for (const auto &[path, was] : opened) paths.insert(path);
    std::vector<std::string> order(paths.begin(), paths.end());
    std::ranges::stable_sort(order, std::greater{}, [](const std::string &path) { return std::ranges::count(path, '/'); });
    for (const std::string &path : order) {
        const std::string rel = path.size() > now.path.size() ? path.substr(now.path.size() + 1) : "";
        if (path.size() < now.path.size() || !folders.contains(rel)) { close_again(path); continue; }
        const auto x = look_at(then, rel), y = look_at(now, rel);
        if (!x || !y) { failed.push_back({rel, words_for(!x ? x.error() : y.error())}); close_again(path); continue; }
        all = all && *x;
        const auto a = at(then, rel), b = at(now, rel);
        if (!*x || !*y || !S_ISDIR((*x)->st_mode) || !S_ISDIR((*y)->st_mode) || !a || !b) { close_again(path); continue; }
        const Fd model(open_raw(a->folder.get(), a->name, O_PATH | O_NOFOLLOW | O_DIRECTORY)), folder(open_raw(b->folder.get(), b->name, O_PATH | O_NOFOLLOW | O_DIRECTORY));
        const Errno code = !model || !folder ? errno : dress(by_number(folder), **x, by_number(model));
        if (code) { failed.push_back({rel, words_for(code)}); close_again(path); }
        opened.erase(path);
    }
    return all || !was_there || is_there(then.path);
}

// The folders above, when they went too, come back as they were, without the rest of what was in them.
Errno Back::parents(const std::string &from, const std::string &to) {
    const std::string then_above(above(from)), now_above(above(to));
    const auto there = look(now_above);
    if (!there) return there.error();
    if (*there || now_above == to) return 0;
    if (const Errno code = parents(then_above, now_above)) return code;
    if (::mkdir(now_above.c_str(), 0777)) return errno;
    const Fd model(open_raw(AT_FDCWD, then_above, O_PATH | O_DIRECTORY)), folder(open_raw(AT_FDCWD, now_above, O_PATH | O_DIRECTORY | O_NOFOLLOW));
    if (!model || !folder) return errno;
    const auto x = status(model.get());
    return x ? dress(by_number(folder), *x, by_number(model)) : errno;
}

// A folder of ours that is closed to us, such as the read-only ones of Go's module cache, opens for a moment.
bool Back::open_up(const Fd &folder, const std::string &path) {
    const auto s = status(folder.get());
    if (!s || s->st_uid != me || (s->st_mode & 0700U) == 0700U) return false;
    if (::chmod(by_number(folder).c_str(), (s->st_mode & 07777U) | 0700U)) return false;
    opened.try_emplace(path, Opened{s->st_mode & 07777U, s->st_dev, s->st_ino});
    return true;
}
void Back::close_again(const std::string &path) {
    const auto it = opened.find(path);
    if (it == opened.end()) return;
    // Only the folder that was opened: something else may have its name by now.
    const Fd folder(open_raw(AT_FDCWD, path, O_PATH | O_NOFOLLOW | O_DIRECTORY));
    if (const auto s = status(folder.get()); s && s->st_ino == it->second.number && s->st_dev == it->second.disk) (void)::chmod(by_number(folder).c_str(), it->second.mode);
    opened.erase(it);
}

// True when what is there has to stay, because the checkpoint made just before could not bring it back: WAS is what that holds.
bool Back::spare(const std::string &rel, const struct stat &s, const std::optional<struct stat> &was) {
    if (S_ISDIR(s.st_mode)) return false;
    // Taking one name of a hard link away changes the change time of the others, by our own doing.
    if (was && same_file(*was, s) && (same_time(was->st_ctim, s.st_ctim) || touched.contains(s.st_ino))) {
        if (s.st_nlink > 1) touched.insert(s.st_ino);
        return false;
    }
    meanwhile.push_back(rel);
    return true;
}

Back::Step Back::bring(const std::string &rel) {
    const auto a = at(then, rel);
    if (!a) return std::unexpected(a.error());
    const auto x = look(a->folder.get(), a->name);
    if (!x || !*x) return std::unexpected(x ? ENOENT : x.error());
    const auto b = at(now, rel);
    if (!b) return std::unexpected(b.error());
    const auto y = look(b->folder.get(), b->name);
    if (!y) return std::unexpected(y.error());
    // A folder in place of a file, or the other way: what comes back is ready before the other goes.
    const bool other_kind = *y && S_ISDIR((*x)->st_mode) != S_ISDIR((*y)->st_mode);
    const int folder = b->folder.get();
    std::string made = next_name();
    if (S_ISDIR((*x)->st_mode)) {
        if (!*y && ::mkdirat(folder, b->name.c_str(), 0700)) return std::unexpected(errno);
        if (other_kind) {
            for (int again = 0; ::mkdirat(folder, made.c_str(), 0700); made = next_name()) if (errno != EEXIST || ++again > 100) return std::unexpected(errno);
            Unplaced unplaced(folder, made, AT_REMOVEDIR);
            if (const auto gone = remove(rel, false); !gone || !*gone) return gone;
            if (::renameat2(folder, made.c_str(), folder, b->name.c_str(), RENAME_NOREPLACE) && (errno != EINVAL || ::renameat(folder, made.c_str(), folder, b->name.c_str()))) return std::unexpected(errno);
            unplaced.leave();
        }
        folders.insert(rel);
        return true;
    }
    bool linked = false;
    if (const auto it = links.find((*x)->st_ino); (*x)->st_nlink > 1 && it != links.end())
        if (const auto other = at(now, it->second.rel); other) {
            if (!::linkat(other->folder.get(), other->name.c_str(), folder, made.c_str(), 0)) {
                const auto s = look(folder, made);
                linked = s && *s && same_file(it->second.file, **s);    // else somebody wrote to it or put another there: ours is made anew
                if (linked) touched.insert((*s)->st_ino);
                else ::unlinkat(folder, made.c_str(), 0);
            } else if (is_full(errno) || errno == EIO || errno == EROFS) return std::unexpected(errno);
        }
    for (int again = 0; !linked; ++again) {
        const Errno code = make(*a, folder, made, **x);
        if (!code) break;
        if (code == EEXIST && again < 100) { made = next_name(); continue; }        // left by one that was killed, long ago
        if (code != EEXIST) ::unlinkat(folder, made.c_str(), 0);
        return std::unexpected(code);
    }
    if (other_kind) {
        Unplaced unplaced(folder, made);
        if (const auto gone = remove(rel, true); !gone) return gone;
        if (const auto still = look(folder, b->name); !still || *still) return still ? Step(false) : std::unexpected(still.error());        // something in there has to stay, so it stays
        unplaced.leave();
    }
    const auto file = look(folder, made);
    const auto went = put_in_place(rel, *b, made);
    if (went && *went && !linked && (*x)->st_nlink > 1 && file && *file) links.insert_or_assign((*x)->st_ino, Linked{rel, **file});
    return went;
}

// What A is, under a name nobody knows yet.
Errno Back::make(const At &a, int folder, const std::string &name, const struct stat &x) const {
    if (S_ISLNK(x.st_mode)) {
        const auto text = text_of_link(a.folder.get(), a.name);
        if (!text) return text.error();
        if (::symlinkat(text->c_str(), folder, name.c_str())) return errno;
        if (!me) { if (::fchownat(folder, name.c_str(), x.st_uid, x.st_gid, AT_SYMLINK_NOFOLLOW)) return errno; }
        else if (const auto s = look(folder, name); s && *s && (*s)->st_gid != x.st_gid && ::fchownat(folder, name.c_str(), static_cast<uid_t>(-1), x.st_gid, AT_SYMLINK_NOFOLLOW) && !is_denied(errno)) return errno;
        const std::array<timespec, 2> times{x.st_atim, x.st_mtim};
        return ::utimensat(folder, name.c_str(), times.data(), AT_SYMLINK_NOFOLLOW) ? errno : 0;
    }
    if (S_ISREG(x.st_mode)) {
        const Fd from(open_raw(a.folder.get(), a.name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK));
        if (!from) return errno;
        const Fd to(open_raw(folder, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
        if (!to) return errno;
        if (const Errno code = copy(from, to, x.st_size)) return code;
        return dress(by_number(to), x, by_number(from));
    }
    if (::mknodat(folder, name.c_str(), x.st_mode, x.st_rdev)) return errno;
    const Fd from(open_raw(a.folder.get(), a.name, O_PATH | O_NOFOLLOW)), to(open_raw(folder, name, O_PATH | O_NOFOLLOW));
    return !from || !to ? errno : dress(by_number(to), x, by_number(from));
}

// Owner, attributes, mode and times of MODEL, in the order that keeps each. HANDLE and MODEL are names from by_number().
Errno Back::dress(const std::string &handle, const struct stat &x, const std::string &model) const {
    const auto s = status(handle);
    if (!s) return errno;
    if (!me) { if (::chown(handle.c_str(), x.st_uid, x.st_gid)) return errno; }
    else if (x.st_gid != s->st_gid && ::chown(handle.c_str(), static_cast<uid_t>(-1), x.st_gid) && !is_denied(errno)) return errno;        // else a group we are not in
    const Attributes want = attributes_of(model), have = attributes_of(handle);
    // Only who may write there sets an attribute, and an access list may take that away: it comes last.
    if (me && want != have && !(s->st_mode & S_IWUSR)) (void)::chmod(handle.c_str(), (s->st_mode & 07777U) | S_IWUSR);
    for (const auto &[name, value] : have) if (!want.contains(name) && ::removexattr(handle.c_str(), name.c_str()) && is_full(errno)) return errno;
    for (const bool list : {false, true})
        for (const auto &[name, value] : want) {
            const auto it = have.find(name);
            if (name.starts_with("system.") != list || (it != have.end() && it->second == value)) continue;
            if (::setxattr(handle.c_str(), name.c_str(), value.data(), value.size(), 0) && is_full(errno)) return errno;
        }
    if (::chmod(handle.c_str(), x.st_mode & 07777U)) return errno;
    const std::array<timespec, 2> times{x.st_atim, x.st_mtim};
    return ::utimensat(AT_FDCWD, handle.c_str(), times.data(), 0) ? errno : 0;
}

// The new file MADE takes its place. What stands there is looked at last, right before the names change hands, and once more after:
// what a program wrote in between goes back where it was.
Back::Step Back::put_in_place(const std::string &rel, const At &place, const std::string &made) {
    const int folder = place.folder.get();
    const char *from = made.c_str(), *to = place.name.c_str();
    Unplaced unplaced(folder, made);
    auto plainly = [&]() -> Step {              // a file system that knows no other way
        if (::renameat(folder, from, folder, to)) return std::unexpected(errno);
        return true;                            // and MADE is gone, or a second name of the very same file, which goes
    };
    for (int again = 0; again < 100; ++again) {
        const auto s = look(folder, place.name), ours = look(folder, made);
        if (!s) return std::unexpected(s.error());
        if (!ours || !*ours) return std::unexpected(ours ? ENOENT : ours.error());
        if (!*s) {
            if (!::renameat2(folder, from, folder, to, RENAME_NOREPLACE)) { unplaced.leave(); return true; }
            if (errno == EINVAL) return plainly();
            if (errno != EEXIST) return std::unexpected(errno);
            continue;
        }
        if (S_ISDIR((*s)->st_mode)) return std::unexpected(EISDIR);
        const auto was = look_at(saved, rel);
        if (!was) return std::unexpected(was.error());
        if (spare(rel, **s, *was)) return false;
        if (::renameat2(folder, from, folder, to, RENAME_EXCHANGE)) {
            if (errno == EINVAL) return plainly();
            if (errno != ENOENT) return std::unexpected(errno);
            continue;
        }
        const auto old = look(folder, made);
        if (old && *old && !same_file(**s, **old)) {
            unplaced.leave();
            return give_back(rel, place, made, (*ours)->st_ino);
        }
        unplaced.leave();                       // the old one is called MADE now, and goes
        if (!::unlinkat(folder, from, 0) || errno == ENOENT) return true;
        failed.push_back({rel, words_for(errno) + ", so what was there is now called " + made});
        return false;
    }
    return std::unexpected(EBUSY);
}

// MADE is what a program wrote, or put there, in the moment before the exchange. It gets its name back.
Back::Step Back::give_back(const std::string &rel, const At &place, const std::string &made, ino_t ours) {
    const int folder = place.folder.get();
    const auto first = look(folder, made);
    for (int again = 0; again < 100; ++again) {
        if (!::renameat2(folder, made.c_str(), folder, place.name.c_str(), RENAME_EXCHANGE)) {
            const auto s = look(folder, made);
            // A newer one stood there already: that one has the name, and the one we held is out of date.
            if (s && *s && (*s)->st_ino != ours && !(first && *first && (*first)->st_ino == (*s)->st_ino)) continue;
            ::unlinkat(folder, made.c_str(), 0);
            meanwhile.push_back(rel);
            return false;
        }
        if (errno == ENOENT && !::renameat2(folder, made.c_str(), folder, place.name.c_str(), RENAME_NOREPLACE)) {
            meanwhile.push_back(rel);
            return false;
        }
    }
    failed.push_back({rel, "it changed at that moment; what a program wrote is now called " + made});
    return false;
}

// Deletes one file, which was S when it was looked at. It steps aside first and is looked at once more: what a program wrote in between
// goes back where it was.
Back::Step Back::let_go(const std::string &rel, int folder, const std::string &name, const struct stat &s) {
    std::string aside = next_name();
    for (int again = 0; ::renameat2(folder, name.c_str(), folder, aside.c_str(), RENAME_NOREPLACE); aside = next_name()) {
        if (errno == ENOENT || (errno == EINVAL && !::unlinkat(folder, name.c_str(), 0))) return true;      // EINVAL: a file system that knows no other way
        if (errno != EEXIST || ++again > 100) return std::unexpected(errno);
    }
    const auto held = look(folder, aside);
    const bool changed = held && *held && !same_file(s, **held);
    const Errno code = !held ? held.error() : changed || !::unlinkat(folder, aside.c_str(), 0) || errno == ENOENT ? 0 : errno;
    if (!changed && !code) return true;
    if (::renameat2(folder, aside.c_str(), folder, name.c_str(), RENAME_NOREPLACE)) {
        failed.push_back({rel, "it changed at that moment; what was there is now called " + aside});
        return false;
    }
    if (code) return std::unexpected(code);
    meanwhile.push_back(rel);
    return false;
}

// Deletes what was added since, never crossing into another subvolume or mount, and never what is not ours.
Back::Step Back::remove(const std::string &rel, bool count) {
    const auto place = at(now, rel);
    if (!place && (place.error() == ENOENT || is_blocked(place.error()))) return true;
    if (!place) return std::unexpected(place.error());
    const auto s = look(place->folder.get(), place->name);
    if (!s) return std::unexpected(s.error());
    if (!*s) return true;
    const bool folder = S_ISDIR((*s)->st_mode);
    if (mounted.contains(rel) || (me && (*s)->st_uid != me) || (folder && !rel.empty() && (*s)->st_ino == 256)) {
        kept.push_back(rel);
        return false;
    }
    if (!folder) {
        const auto was = look_at(saved, rel);
        if (!was) return std::unexpected(was.error());
        if (spare(rel, **s, *was)) return false;
        const auto went = let_go(rel, place->folder.get(), place->name, **s);
        if (went && *went) removed += count;
        return went;
    }
    std::vector<std::string> waiting{rel}, clear;
    while (!waiting.empty()) {
        clear.push_back(std::move(waiting.back()));
        waiting.pop_back();
        const std::string one = clear.back();
        if (const Errno code = empty(one, (*s)->st_dev, count, waiting)) return std::unexpected(code);
    }
    for (const std::string &one : clear | std::views::reverse) {
        for (bool first = true;; first = false) {
            const auto in = at(now, one);
            if (!in && in.error() == ENOENT) break;
            if (!in) return std::unexpected(in.error());
            if (!::unlinkat(in->folder.get(), in->name.c_str(), AT_REMOVEDIR) || errno == ENOTEMPTY || errno == ENOENT || errno == EEXIST) break;
            const Errno code = errno;
            if (!first || !is_denied(code) || !open_up(in->folder, folder_of(one))) return std::unexpected(code);
        }
    }
    return true;
}

// Deletes the files in one folder and adds the folders in it to INSIDE.
Errno Back::empty(const std::string &rel, dev_t disk, bool count, std::vector<std::string> &inside) {
    const std::string below = rel.empty() ? "" : "/" + rel;
    auto open_it_up = [&] { const auto itself = open_inside(now.folder.get(), now.name + below, O_PATH | O_DIRECTORY); return itself && open_up(*itself, path_of(rel)); };
    auto open = [&] { return open_inside(now.folder.get(), now.name + below, O_RDONLY | O_DIRECTORY); };
    auto folder = open();
    if (!folder && is_denied(folder.error()) && open_it_up()) folder = open();
    if (!folder) return folder.error() == ENOENT ? 0 : folder.error();
    const auto own = status(folder->get());
    if (!own) return errno;
    if (own->st_dev != disk || (own->st_ino == 256 && !rel.empty())) { kept.push_back(rel); return 0; }     // it was exchanged a moment ago
    const auto names = names_in(*folder);
    if (!names) return names.error();
    const auto before = open_inside(saved.folder.get(), saved.name + below, O_PATH | O_DIRECTORY);
    const bool shut = !before && before.error() != ENOENT && !is_blocked(before.error());
    for (const std::string &name : *names) {
        if (is_stopped()) return EINTR;
        const auto s = look(folder->get(), name);
        if (!s) return s.error();
        if (!*s) continue;
        const std::string one = rel.empty() ? name : rel + "/" + name;
        if (stays(one, **s, disk)) { kept.push_back(one); continue; }
        if (S_ISDIR((*s)->st_mode)) { inside.push_back(one); continue; }
        if (shut) return before.error();            // what the checkpoint holds cannot be seen, so nothing goes
        const auto was = before ? look(before->get(), name) : std::nullopt;
        if (!was) return was.error();
        if (spare(one, **s, *was)) continue;
        auto went = let_go(one, folder->get(), name, **s);
        if (!went && is_denied(went.error()) && open_it_up()) went = let_go(one, folder->get(), name, **s);
        if (!went) return went.error();
        if (*went) removed += count;
    }
    return 0;
}

}
