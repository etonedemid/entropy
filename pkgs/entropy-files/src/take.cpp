// Author: etonedemid
// What changes files: bringing them here, new names, the trash, the clipboard. copy.cpp does the moving itself.
#include "desk.hpp"
#include "entry.hpp"
#include <algorithm>
#include <entropy/run.hpp>
#include <functional>
#include <set>
#include <sys/resource.h>

using namespace entropy;
using std::chrono::milliseconds;

namespace desk {

namespace {

// ---- a new name

// Is TO there under just these letters? On a stick "a" and "A" are one name, and a file may change from the one to the other.
bool other_letters_only(const Fd &where, const std::string &name, const std::string &to) {
    const auto old = status_at(where.get(), name, false), there = status_at(where.get(), to, false);
    if (!old || !there || !Look::of(*old).is(Look::of(*there))) return false;
    const auto all = entries(where, 5'000'000);
    return all && !std::ranges::contains(*all, to, &Entry::name);
}

// IS: how the file looked before LAUNCHER was read out of it.
Result<std::string> rename_launcher(const std::string &path, const struct stat &is, const Launcher &launcher, const std::string &typed) {
    std::string name;
    for (const auto &[from, to] : pieces(typed)) (name += name.empty() ? "" : " ") += typed.substr(from, to - from);
    if (name.empty()) return fail("a launcher needs a name");
    if (!json_read::valid_utf8(name)) return fail("a launcher cannot have this name");
    // The rest of a longer one would be gone afterwards.
    if (is.st_size > static_cast<off_t>(largest_launcher)) return fail("it is too large to be changed");
    auto at = placed(path);
    if (!at) return std::unexpected(std::move(at.error()));
    const std::string text = launcher.renamed(name), beside = part_name();
    if (text.empty()) return fail("it cannot be written");
    clear_leftovers(at->folder);
    const Fd file(open_raw(at->folder.get(), beside, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
    if (!file) return why(errno);
    // One of the system's is trusted without this mark, ours is not.
    auto done = write_all(file, text, "it");
    const auto now = status(path);
    if (done && (::fchmod(file.get(), (is.st_mode & 07777U) | S_IXUSR) || ::fsync(file.get()))) done = why(errno);
    if (done && (!now || !Look::of(is).same(Look::of(*now)))) done = fail("it has changed meanwhile");
    if (done && ::renameat(at->folder.get(), beside.c_str(), at->folder.get(), at->name.c_str())) done = why(errno);
    if (done) { fasten(at->folder, at->name); return at->name; }
    if (done.error().code) done = why(done.error().code);
    (void)::unlinkat(at->folder.get(), beside.c_str(), 0);
    return std::unexpected(std::move(done.error()));
}

Result<std::string> rename_one(const std::string &path, const std::string &typed) {
    const auto before = status(path);
    if (const auto launcher = Launcher::of(path); launcher && before) {
        const auto may = trusted(path);
        if (!may) return std::unexpected(may.error());
        if (*may) return rename_launcher(path, *before, *launcher, typed);
    }
    auto name = proper(typed);
    if (!name) return name;
    auto at = placed(path);
    if (!at) return std::unexpected(std::move(at.error()));
    if (*name == at->name) return name;
    const auto is = status_at(at->folder.get(), at->name, false);
    if (!is) return why(errno);
    if (other_letters_only(at->folder, at->name, *name)) {
        // To the disk that is the name it has already, and nothing to do: so it goes by way of another one.
        auto between = settle(at->folder, at->name, at->folder, *name, is_tree(*is));
        if (!between) return between;
        const auto there = rename_new(at->folder, *between, at->folder, *name, is_tree(*is));
        if (there) return name;
        (void)rename_new(at->folder, *between, at->folder, at->name, is_tree(*is));
        return std::unexpected(there.error());
    }
    auto done = rename_new(at->folder, at->name, at->folder, *name, is_tree(*is));
    if (done) return name;
    return done.error().code == EEXIST || done.error().code == ENOTEMPTY ? fail("there is a " + *name + " already") : std::unexpected(std::move(done.error()));
}

// ---- bringing

enum class How { move, copy, link };

// Does WHERE lie in the folder PATH, whatever ways lead there?
bool lies_in(const Fd &where, const std::string &where_path, const std::string &path) {
    const std::string outer = real(path), inner = real(where_path);
    if (outer == "/" || inner == outer || inner.starts_with(outer + "/")) return true;
    const auto is = status(path);
    if (!is) return false;
    const Look folder = Look::of(*is);
    auto at = status(where.get());
    Fd here(open_raw(where.get(), ".", O_PATH | O_DIRECTORY));
    for (int steps = 0; at && here && steps < 4096; ++steps) {
        const Look now = Look::of(*at);
        if (now.is(folder)) return true;
        here = Fd(open_raw(here.get(), "..", O_PATH | O_DIRECTORY));
        at = here ? status(here.get()) : std::nullopt;
        if (at && Look::of(*at).is(now)) return false;
    }
    return false;
}

class Taker {
    How how;
    std::string path;       // of the folder that everything goes to
    Fd where;
    std::vector<std::string> &names;    // what everything got
    Troubles &late;                     // what is here all the same
    // Small files that are here already and wait for one sync for all of them: each by itself would take ten milliseconds.
    struct Waiting { std::string from, name; Copied copied; Look here; };
    std::vector<Waiting> waiting{};
    std::set<std::string> waits{};
    std::chrono::steady_clock::time_point since{};

    Result<> synced() {
        if (waiting.size() > 16) return all_on_disk(where);
        // One that has gone meanwhile says nothing about the disk.
        for (const Waiting &one : waiting) if (const auto safe = on_disk(where, one.name); !safe && safe.error().code != ENOENT) return safe;
        return folder_on_disk(where);
    }

    // The old ones go only when the new ones would be there after a power cut, too.
    void finish() {
        if (waiting.empty()) return;
        const auto safe = synced();
        for (const Waiting &one : waiting) {
            Result<> gone = safe;
            if (!gone) {
                // What lies here may be half of it, and nothing of the old ones has gone: so this one goes, unless it is somebody else's.
                if (const auto now = status_at(where.get(), one.name, false); now && one.here.as_made(Look::of(*now))) (void)::unlinkat(where.get(), one.name.c_str(), 0);
                std::erase(names, one.name);
            } else if (gone = arrived(where, one.name, one.copied); gone) {
                const auto at = placed(one.from);
                gone = at ? delete_copied(at->folder, one.copied) : at.error().code == ENOENT ? Result<>() : std::unexpected(at.error());
            }
            if (!gone) late.push_back({one.copied.name, gone.error().text});
        }
        waiting.clear();
        waits.clear();
    }

    // The name it got; nothing where it was here already.
    Result<std::optional<std::string>> one(const std::string &from) {
        if (from == "/") {
            if (how != How::link) return fail("a folder does not fit into itself");
            return linked(from, "system", true);
        }
        if (waits.contains(from)) finish();         // named twice: it is gone, as with any other order
        auto at = placed(from);
        if (!at) return std::unexpected(std::move(at.error()));
        const auto is = status_at(at->folder.get(), at->name, false);
        if (!is) return why(errno);
        const bool tree = is_tree(*is);
        if (tree) finish();                         // some of them may lie in it
        if (how == How::link) return linked(from, at->name, tree);
        if (tree && lies_in(where, path, from)) return fail("a folder does not fit into itself");
        if (how == How::move) {
            const auto a = status(at->folder.get()), b = status(where.get());
            if (a && b && Look::of(*a).is(Look::of(*b))) return std::nullopt;
        }
        // A stick or an archive must not say that a launcher may run.
        std::optional<bool> run;
        if (S_ISREG(is->st_mode) && Launcher::of(from)) run = ours(from) && trusted(from).value_or(false);
        const auto mark = [&](const std::string &name) {
            const auto now = status_at(where.get(), name, false);
            if (!run || !now || !S_ISREG(now->st_mode)) return;
            const mode_t mode = now->st_mode & 07777U, wanted = *run ? mode | S_IXUSR : mode & ~static_cast<mode_t>(0111);
            if (mode != wanted) (void)!::fchmodat(where.get(), name.c_str(), wanted, 0);
        };
        if (how == How::move) {
            auto done = settle(at->folder, at->name, where, at->name, tree);
            if (done) { mark(*done); return *done; }
            if (done.error().code != EXDEV) return std::unexpected(std::move(done.error()));
        }
        Part part(where);
        auto copied = copy(at->folder, at->name, where, part.called());
        if (!copied) return std::unexpected(std::move(copied.error()));
        mark(part.called());
        const bool small = !tree && is->st_size < (1 << 20);
        const auto made = status_at(where.get(), part.called(), false);
        if (how == How::move && !small) if (const auto safe = on_disk(where, part.called()); !safe) return std::unexpected(safe.error());
        auto name = part.take_name(at->name, tree);
        if (!name) return std::unexpected(std::move(name.error()));
        if (how == How::move && small) {
            if (waiting.empty()) since = std::chrono::steady_clock::now();
            waits.insert(from);
            waiting.push_back({from, *name, std::move(*copied), made ? Look::of(*made) : Look()});
        } else if (how == How::move) {
            Result<> gone = name_on_disk(where, *name);
            if (gone) gone = arrived(where, *name, *copied);
            if (gone) gone = delete_copied(at->folder, *copied);
            if (!gone) late.push_back({at->name, gone.error().text});
        }
        return std::move(*name);
    }

    Result<std::optional<std::string>> linked(const std::string &to, const std::string &wanted, bool folder) {
        for (int tries = 0; tries < 1000; ++tries) {
            std::string name = free_name(where, wanted, folder);
            if (!::symlinkat(to.c_str(), where.get(), name.c_str())) return name;
            if (errno != EEXIST) return why(errno);
        }
        return why(EEXIST);
    }
public:
    Taker(How work, std::string to, Fd folder, std::vector<std::string> &given, Troubles &told) : how(work), path(std::move(to)), where(std::move(folder)), names(given), late(told) {}

    // One after the other; a mistake with one does not stop the rest. False when somebody stopped it.
    bool all(const std::vector<std::string> &paths, Troubles &bad) {
        clear_leftovers(where);
        for (const std::string &from : paths) {
            const std::string clean = plain(from);
            auto done = one(clean);
            if (done && *done) names.push_back(std::move(**done));
            const bool ends = stopped || (!done && done.error().code == was_stopped);
            if (!done && !ends) bad.push_back({std::string(base_name(clean)), done.error().text});
            if (ends || (!waiting.empty() && std::chrono::steady_clock::now() - since > std::chrono::seconds(1))) finish();
            if (ends) return false;
        }
        finish();
        return true;
    }
};

int bring(How how, const std::string &to, const Result<std::vector<std::string>> &paths) {
    if (!paths) return tell(paths.error());
    if (to.empty() || !is_folder(to)) return tell(Error{"there is no desktop folder"});
    auto where = open_folder(to);
    if (!where) return tell(why(where.error().code).error());
    std::vector<std::string> names;
    Troubles bad, late;
    const bool whole = Taker(how, to, std::move(*where), names, late).all(*paths, bad);
    if (!whole) return 1;
    bad.insert(bad.end(), late.begin(), late.end());
    print_names(names);
    return tell(bad);
}

Result<std::vector<std::string>> paths_of(const std::vector<std::string> &addresses) {
    std::vector<std::string> out;
    for (const std::string &address : addresses) {
        if (address.empty() || address.starts_with('#')) continue;
        // Anything but a file of this computer may still have a path here, through gvfs.
        const bool near = g_ascii_strncasecmp(address.c_str(), "file:", 5) == 0;
        const auto path = near ? own(g_filename_from_uri(address.c_str(), nullptr, nullptr)) : own(g_file_get_path(own(g_file_new_for_uri(address.c_str())).get()));
        if (!path) return fail("only files of this computer");
        out.push_back(said(path));
    }
    return out;
}

// What whoever started us writes, until it ends or says nothing for ten seconds; then the rest is missing, and it is no list.
std::string told_on_stdin() {
    constexpr std::size_t limit = 256U << 20U;
    std::string out;
    std::vector<char> room(1U << 16U);
    while (out.size() < limit) {
        pollfd ends{STDIN_FILENO, POLLIN, 0};
        const int ready = ::poll(&ends, 1, 10000);
        if (ready < 0 && errno == EINTR) continue;
        const ssize_t n = ready > 0 ? ::read(STDIN_FILENO, room.data(), room.size()) : -1;
        if (n < 0 && ready > 0 && errno == EINTR) continue;
        if (n < 0) return {};
        if (n == 0) return out;
        out.append(room.data(), static_cast<std::size_t>(n));
    }
    return {};
}

// ---- in a process of its own

volatile std::sig_atomic_t child = 0;

void on(std::initializer_list<int> signals, void (*what)(int)) {
    struct sigaction act{};
    act.sa_handler = what;      // without SA_RESTART: a call that waits ends
    for (const int one : signals) (void)::sigaction(one, &act, nullptr);
}

// A shell that starts anew kills its helpers, and a big copy should not end with it. Whoever stops us stops the copy.
int outlive(const std::function<int()> &work) {
    sigset_t ends, before;
    ::sigemptyset(&ends);
    for (const int one : {SIGTERM, SIGINT, SIGHUP}) ::sigaddset(&ends, one);
    ::sigprocmask(SIG_BLOCK, &ends, &before);       // none gets lost between the two
    const pid_t made = ::fork();
    if (made < 0) { ::sigprocmask(SIG_SETMASK, &before, nullptr); return tell(why(errno).error()); }
    if (made > 0) {
        child = made;
        on({SIGTERM, SIGINT, SIGHUP}, [](int) { (void)::kill(static_cast<pid_t>(child), SIGTERM); });
        ::sigprocmask(SIG_SETMASK, &before, nullptr);
        int how = 0;
        pid_t got;
        do got = ::waitpid(made, &how, 0); while (got < 0 && errno == EINTR);
        return got == made && WIFEXITED(how) ? WEXITSTATUS(how) : 1;
    }
    ::setsid();
    on({SIGTERM, SIGINT, SIGHUP}, [](int) { stopped = 1; });
    on({SIGXFSZ}, SIG_IGN);                         // a limit on the size of files is an error like any other
    ::sigprocmask(SIG_SETMASK, &before, nullptr);
    // Folders in folders hold two descriptors each.
    rlimit files{};
    if (!::getrlimit(RLIMIT_NOFILE, &files) && files.rlim_cur < files.rlim_max) {
        files.rlim_cur = std::min<rlim_t>(files.rlim_max, 8192);
        (void)::setrlimit(RLIMIT_NOFILE, &files);
    }
    return work();
}

Result<std::string> clipboard(std::vector<std::string> words) {
    words.insert(words.begin(), "wl-paste");
    auto answer = run({.words = std::move(words), .time = milliseconds(5000), .answer = true, .limit = 64U << 20U});
    if (!answer) return std::unexpected(std::move(answer.error()));
    return std::move(answer->text);
}

int from_clipboard(const std::string &to) {
    const auto kinds = clipboard({"-l"});
    if (!kinds) return tell(kinds.error());
    const auto there = lines(*kinds);
    if (!std::ranges::contains(there, "text/uri-list")) return 0;
    bool cut = false;
    if (std::ranges::contains(there, "application/x-kde-cutselection")) {
        const auto said_so = clipboard({"-n", "-t", "application/x-kde-cutselection"});
        if (!said_so) return tell(said_so.error());
        cut = trim(*said_so) == "1";
    }
    const auto list = clipboard({"-n", "-t", "text/uri-list"});
    if (!list) return tell(list.error());
    std::vector<std::string> addresses;
    for (const auto line : lines(*list)) addresses.emplace_back(trim(line));
    return bring(cut ? How::move : How::copy, to, paths_of(addresses));
}

}

int rename(Words words) {
    const auto path = local(words[0]);
    if (!path) return tell(path.error());
    const auto done = rename_one(*path, words[1]);
    if (!done) return tell({{std::string(base_name(*path)), done.error().text}});
    print_names({*done});
    return 0;
}

int make_folder(Words words) {
    const std::string to = desktop();
    if (to.empty()) return tell(Error{"there is no desktop folder"});
    const auto name = proper(words.front());
    if (!name) return tell(name.error());
    if (const auto made = make_folders(to); !made) return tell(why(made.error().code).error());
    const auto where = open_folder(to);
    if (!where) return tell(why(where.error().code).error());
    for (int tries = 0; tries < 1000; ++tries) {
        const std::string free = free_name(*where, *name, true);
        if (!::mkdirat(where->get(), free.c_str(), 0777)) { print_names({free}); return 0; }
        if (errno != EEXIST) break;
    }
    return tell(why(errno).error());
}

int take(Words words) {
    const std::string &what = words[0];
    if (what != "move" && what != "copy" && what != "link") return tell(Error{"move, copy or link"});
    const auto given = Json::parse(told_on_stdin());
    if (!given || given->type != Json::Array || !std::ranges::all_of(given->items, &Json::is_string)) return tell(Error{"the list of files cannot be read"});
    std::vector<std::string> addresses;
    for (const Json &one : given->items) addresses.push_back(one.text);
    // An address may ask GIO, which starts threads: those of before a fork are not there after it.
    return outlive([&] {
        const auto to = local(words[1]);
        return to ? bring(what == "move" ? How::move : what == "copy" ? How::copy : How::link, *to, paths_of(addresses)) : tell(to.error());
    });
}

int paste(Words words) {
    return outlive([&] { return from_clipboard(words.front()); });
}

int copy_out(Words words) {
    std::string text;
    for (const std::string &word : words) {
        const auto path = local(word);
        if (!path) return tell(path.error());
        text += said(own(g_file_get_uri(own(g_file_new_for_path(path->c_str())).get()))) + "\r\n";
    }
    if (text.empty()) text = "\r\n";
    // The shell's own program keeps the clipboard, where it is there; it takes a file, and ours has no name.
    if (!program("entropy-feed").empty()) {
        const Fd file(::memfd_create("files", MFD_CLOEXEC));
        if (file && write_all(file, text, "it")) {
            const std::string at = "/proc/" + std::to_string(::getpid()) + "/fd/" + std::to_string(file.get());
            const auto done = entropy::run({.words = {"entropy-feed", "clipboard-paste-file", "--copy-only", "text/uri-list", at}, .time = milliseconds(5000)});
            if (done && done->code == 0) return 0;
        }
    }
    const auto done = entropy::run({.words = {"wl-copy", "-t", "text/uri-list"}, .time = milliseconds(5000), .input = text});
    if (!done) return tell(done.error());
    return done->code ? tell(Error{"the clipboard does not take it"}) : 0;
}

int trash(Words words) {
    Troubles bad;
    for (const std::string &word : words) {
        const auto path = local(word);
        if (!path) { bad.push_back({word, path.error().text}); continue; }
        Problem wrong;
        if (!g_file_trash(own(g_file_new_for_path(path->c_str())).get(), nullptr, wrong.at())) bad.push_back({std::string(base_name(*path)), wrong.text()});
    }
    return tell(bad);
}

int allow(Words words) {
    const auto path = local(words.front());
    if (!path) return tell(path.error());
    const auto may = trusted(*path);
    if (!may) return tell(may.error());
    if (*may) return 0;
    const auto is = status(*path);
    if (!is) return tell(why(errno).error());
    if (is_link(*path) && is->st_mode & S_IXUSR) return tell(Error{"it is on another disk; copy it here first"});
    if (::chmod(path->c_str(), (is->st_mode & 07777U) | S_IXUSR)) return tell(why(errno).error());
    return 0;
}

}
