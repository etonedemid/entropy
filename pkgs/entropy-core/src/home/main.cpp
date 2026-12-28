// Author: etonedemid
// entropy-move-home: a home of the time before Entropy had its own names gets the names of today, and gets them back for a
// system of before. The login runs it before the desktop starts. docs/omarchy.md says what it does.
#include "entropy/lock.hpp"
#include "entropy/run.hpp"
#include "moves.hpp"
#include <cstdio>
#include <ctime>
#include <exception>
#include <grp.h>
#include <map>

using namespace entropy;
using namespace home;

namespace {

constexpr std::string_view usage = R"(Usage: entropy-move-home [--dry-run]
       entropy-move-home --back [--dry-run]
       entropy-move-home --report

Moves the settings in your home from the folders and names of an earlier Entropy to those of today. The login does this by itself.
The files of before are kept in ~/.local/state/entropy/moved.

  --dry-run   say what would change, and change nothing
  --back      give the old names back, for a system that knows only those
  --report    what the last move did
)";
constexpr const char *helper = "/var/lib/entropy/home-back", *unit = "/etc/systemd/system/entropy-home-back.service", *wish = "/etc/systemd/system/greetd.service.wants/entropy-home-back.service";

struct Wish {
    std::string root{}, home{}, into{}, out_of{}, programs{};
    bool dry = false, back = false, every = false, tell = false, report = false, look = false;
};

void say(std::string_view text) { (void)write_all(STDOUT_FILENO, text, "the terminal"); }
int complain(const Error &error) {
    (void)write_all(STDERR_FILENO, "entropy-move-home: " + error.text + "\n", "the terminal");
    return 1;
}
bool russian() {
    for (const char *name : {"LC_ALL", "LC_MESSAGES", "LANG"})
        if (std::string value = environment(name); !value.empty()) return value.starts_with("ru");
    return false;
}

std::string checkpoint() {
    auto made = run({.words = {"entropy", "reverse", "mark", "--json", "before the move to Entropy's names"}, .time = std::chrono::seconds(6), .answer = true});
    if (!made || made->code) return {};
    const std::size_t at = made->text.find("\"id\": \"");
    return at == std::string::npos ? std::string() : made->text.substr(at + 7, made->text.find('"', at + 7) - at - 7);
}
std::string date() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
    ::localtime_r(&now, &parts);
    std::array<char, 32> text{};
    return {text.data(), std::strftime(text.data(), text.size(), "%Y-%m-%d %H:%M", &parts)};
}

int move(const Wish &w) {
    if (!w.dry && !wanted(w.home, w.root)) return 0;
    const std::string folder = Journal::place(w.home);
    std::optional<Lock> lock;
    std::string point;
    if (!w.dry) {
        if (auto made = make_folders(folder); !made) return complain(made.error());
        auto taken = Lock::take(folder + "/.lock", Deadline(std::chrono::seconds(10)));
        if (!taken) return complain(taken.error());
        lock = std::move(*taken);
        if (!wanted(w.home, w.root)) return 0;      // another login did it
        if (w.root.empty()) point = checkpoint();
    }
    auto said = forward(w.home, w.root, w.dry, std::move(point));
    if (!said) return complain(said.error());
    if (w.dry) {
        const std::string text = said->text(true);
        say(text.empty() ? "Nothing in this home has the old names.\n" : text);
        return 0;
    }
    if (!said->nothing() || !said->bad.empty()) {
        // One report a move; a later small one does not take the place of the first.
        const std::string file = folder + "/report.txt", had = text_of(file);
        (void)write_file(file, date() + "\n" + said->text(false) + (had.empty() ? "" : "\n" + had));
        if (!said->nothing()) (void)write_file(folder + "/tell", "");
    }
    told(w.home);
    for (const auto &bad : said->bad) (void)complain(Error{bad, 0});
    return said->bad.empty() ? 0 : 1;
}

int back(const Wish &w) {
    const std::string folder = Journal::place(w.home);
    if (!is_folder(folder)) return 0;
    std::optional<Lock> lock;
    if (!w.dry) {
        auto taken = Lock::take(folder + "/.lock", Deadline(std::chrono::seconds(10)));
        if (!taken) return complain(taken.error());
        lock = std::move(*taken);
    }
    auto said = backward(w.home, w.root, w.dry);
    if (!said) return complain(said.error());
    if (w.dry) {
        const std::string text = said->text(true);
        say(text.empty() ? "This home has the old names.\n" : text);
        return 0;
    }
    ::unlink((folder + "/tell").c_str());
    if (!said->nothing()) (void)write_file(folder + "/report.txt", date() + ", back to the old names\n" + said->text(false) + "\n" + text_of(folder + "/report.txt"));
    told(w.home);
    for (const auto &bad : said->bad) (void)complain(Error{bad, 0});
    return said->bad.empty() ? 0 : 1;
}

// Once the desktop is there: the wider look for commands of before, and a word about it.
int tell(const Wish &w) {
    const std::string folder = Journal::place(w.home), mark = folder + "/tell", report = folder + "/report.txt";
    if (!exists(mark)) return 0;
    const auto list = callers(w.home, w.root, Deadline(std::chrono::seconds(20)));
    if (!list.empty()) {
        if (auto kept = keep_commands(w.home, list); !kept) (void)complain(kept.error());
        std::string text;
        for (const bool by_path : {false, true}) {
            if (std::ranges::none_of(list, [&](const Caller &one) { return one.by_path == by_path; })) continue;
            text += by_path ? "\nCommands called by a path that is gone; their names begin with entropy- now:\n" : "\nCommands that go on under their old names, by links in ~/.local/bin:\n";
            for (const auto &one : list) if (one.by_path == by_path) text += "  " + one.command + ", in " + (one.file.starts_with('/') ? "" : "~/") + one.file + "\n";
        }
        const std::string had = text_of(report);
        // Into the first part, which is about this move.
        const std::size_t end = had.find("\n\n20");
        (void)write_file(report, end == std::string::npos ? had + text : had.substr(0, end + 1) + text + had.substr(end + 1));
    }
    ::unlink(mark.c_str());
    const bool ru = russian();
    const std::string title = ru ? "Настройки перенесены" : "Your settings have moved";
    const std::string body = std::string(ru ? "Теперь они в ~/.config/entropy. Отчёт:" : "They are in ~/.config/entropy now. The report:") + " ~/.local/state/entropy/moved/report.txt";
    auto sent = run({.words = {"entropy-notification-send", title, body}, .time = std::chrono::seconds(5)});
    return sent && !sent->code ? 0 : 1;
}

// Every account with a home that has moved, one after the other, each as itself.
int every(const Wish &w) {
    if (::geteuid() != 0) return complain(Error{"--every-home is for root", 0});
    int bad = 0;
    const std::string accounts = text_of(w.root + "/etc/passwd");
    for (std::string_view line : lines(accounts)) {
        std::vector<std::string_view> part;
        for (std::string_view rest = line;; rest.remove_prefix(rest.find(':') + 1)) {
            part.push_back(rest.substr(0, rest.find(':')));
            if (!rest.contains(':')) break;
        }
        if (part.size() != 7) continue;
        const auto uid = number<uid_t>(part[2]), gid = number<gid_t>(part[3]);
        if (!uid || !gid || *uid < 1000 || *uid >= 60000 || !part[5].starts_with('/')) continue;
        const pid_t child = ::fork();
        if (child < 0) return complain(Error{"cannot start a second process", errno});
        if (child == 0) {
            const gid_t group = *gid;
            if (::setgroups(1, &group) || ::setresgid(group, group, group) || ::setresuid(*uid, *uid, *uid)) ::_exit(1);
            Wish one = w;
            one.home = real_path(std::string(part[5]));
            int code = 1;
            try { code = one.home.size() > 1 ? back(one) : 0; } catch (const std::exception &error) { (void)complain(Error{error.what(), 0}); }
            ::_exit(code);
        }
        int how = 0;
        while (::waitpid(child, &how, 0) < 0 && errno == EINTR) {}
        if (how) bad = 1;
    }
    return bad;
}

// An older system gets what it needs to take the homes back when it starts next. Nothing else there changes.
Result<> into(const std::string &root) {
    if (!is_folder(root + "/etc/systemd/system")) return fail(root + " is no system");
    const std::string folder = root + helper;
    if (auto made = make_folders(folder); !made) return made;
    auto self = read_file("/proc/self/exe", 64U << 20U);
    if (!self) return std::unexpected(std::move(self.error()));
    const std::string own = folder + "/entropy-move-home";
    if (auto done = write_file(own, *self); !done) return done;
    if (::chmod(own.c_str(), 0755)) return failed(errno, "cannot set the mode of", own);
    const std::string text = std::string("# The homes get the names back that this system knows. Made by entropy-move-home --into; --out-of takes it away.\n") +
        "[Unit]\nDescription=Homes get their old names back\nBefore=greetd.service\nAfter=local-fs.target\nRequiresMountsFor=/home " + helper + "\n"
        "ConditionPathExists=/usr/share/omarchy/shell/shell.qml\n\n"
        "[Service]\nType=oneshot\nExecStart=" + helper + "/entropy-move-home --every-home --back\nTimeoutStartSec=60\n";
    if (auto done = write_file(root + unit, text); !done) return done;
    const std::string link = root + wish;
    if (auto made = make_folders(std::string(folder_of(link))); !made) return made;
    if (auto done = point(link, "../entropy-home-back.service"); !done) return done;
    ::sync();
    return {};
}
Result<> out_of(const std::string &root) {
    const std::string link = root + wish;
    ::unlink(link.c_str());
    ::rmdir(std::string(folder_of(link)).c_str());
    ::unlink((root + unit).c_str());
    return remove_tree(root + helper);
}

// The launchers that the installer put into /usr/local/share for every account. One that gets another name stays beside the new one: its
// path is said, for the next start to take it away. What each was and what it became is kept, for the way back.
constexpr std::string_view shared = "/usr/local/share/applications/", kept = "/var/lib/entropy/launchers";
// On the disk before it has the name: after a power cut an empty launcher would pass for somebody's own.
Result<> launcher(const std::string &path, std::string_view text) {
    const auto old = status(path, false);
    auto beside = Beside::of(path, old ? old->st_mode & 0777U : 0644U);
    if (!beside) return std::unexpected(std::move(beside.error()));
    if (::fchmod(beside->file().get(), old ? old->st_mode & 07777U : 0644U)) return failed(errno, "cannot set the mode of", path);
    if (auto done = write_all(beside->file(), text, path); !done) return done;
    return ::fsync(beside->file().get()) ? failed(errno, "cannot write", path) : beside->keep();
}
int programs_back(const std::string &root) {
    const std::string folder = root + std::string(shared), all = root + std::string(kept);
    const World world(root, "", true);
    int bad = 0;
    for (const auto &old : entries(all)) {
        const std::string place = all + "/" + old.name;
        for (const auto &now : entries(place)) {
            if (now.name == "was") continue;
            const std::string text = text_of(folder + now.name);
            if (text.empty()) continue;         // somebody deleted it
            const bool same = text == text_of(place + "/" + now.name);
            if (auto done = launcher(folder + old.name, same ? text_of(place + "/was") : rewrite(text, Kind::text, world).text); !done) bad = complain(done.error());
            else if (now.name != old.name) say(std::string(shared) + now.name + "\n");
        }
    }
    if (!bad) (void)remove_tree(all);
    return bad;
}
int programs(const std::string &root) {
    const std::string folder = root + std::string(shared), all = root + std::string(kept);
    const World world(root, "", false);
    // A run before this one, when a power cut had left half of the programs there: its launchers by the name they have now, and which they had.
    std::map<std::string, std::string> ours;
    for (const auto &old : entries(all))
        for (const auto &now : entries(all + "/" + old.name))
            if (now.name != "was") ours.emplace(now.name, old.name);
    int bad = 0;
    for (const auto &entry : entries(folder)) {
        const std::string file = folder + entry.name;
        const auto what = status(file, false);
        if (!entry.name.ends_with(".desktop") || !what || !S_ISREG(what->st_mode)) continue;
        const auto text = read_file(file, 1U << 20U);
        if (!text) { bad = complain(text.error()); continue; }
        const auto run = ours.find(entry.name);
        const bool known = run != ours.end();
        const std::string &first = known ? run->second : entry.name, place = all + "/" + first;
        const auto gone = [&] { say(std::string(shared) + entry.name + "\n"); };
        if (!known && exists(place + "/was") && *text == text_of(place + "/was")) {
            // The new one is there, and this one goes at the next start.
            const auto one = std::ranges::find(ours, first, &std::pair<const std::string, std::string>::second);
            if (one != ours.end() && !text_of(folder + one->first).empty()) { gone(); continue; }
        }
        // As that run left it: from the start again. Otherwise somebody changed it since, and that stays.
        const bool same = known && *text == text_of(place + "/" + entry.name);
        const Rewritten now = rewrite(same ? text_of(place + "/was") : *text, Kind::text, world);
        std::string name = entry.name == first ? new_name(first, world) : entry.name;
        if (name.empty()) name = entry.name;
        // It lies there already when somebody went back and comes here again before a restart.
        const auto there = status(folder + name, false);
        if (name != entry.name && there && (!S_ISREG(there->st_mode) || there->st_size) && text_of(folder + name) != now.text) {
            if (!known) continue;
            name = entry.name;
        }
        if (name == entry.name && now.text == *text) continue;
        auto done = make_folders(place);
        if (done && !known) done = launcher(place + "/was", *text);
        if (done) done = launcher(place + "/" + name, known && !same ? text_of(place + "/" + entry.name) : now.text);
        if (done) done = launcher(folder + name, now.text);
        if (!done) { bad = complain(done.error()); continue; }
        if (name == entry.name) continue;
        if (known) ::unlink((place + "/" + entry.name).c_str());
        gone();
    }
    return bad;
}

int work(std::span<char *> arguments) {
    Wish w{.home = environment("HOME")};
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        const std::string_view word(arguments[i]);
        const auto value = [&](std::string &into_this) {
            if (i + 1 >= arguments.size()) return false;
            into_this = arguments[++i];
            return true;
        };
        bool good = true;
        if (word == "--dry-run") w.dry = true;
        else if (word == "--back") w.back = true;
        else if (word == "--tell") w.tell = true;
        else if (word == "--report") w.report = true;
        else if (word == "--wanted") w.look = true;
        else if (word == "--every-home") w.every = true;
        else if (word == "--into") good = value(w.into);
        else if (word == "--out-of") good = value(w.out_of);
        else if (word == "--programs") good = value(w.programs);
        else if (word == "--home") good = value(w.home);
        else if (word == "--root") good = value(w.root);
        else if (word == "--help" || word == "-h") { say(usage); return 0; }
        else good = false;
        if (!good) { (void)write_all(STDERR_FILENO, usage, "the terminal"); return 2; }
    }
    ::umask(022);
    if (w.root == "/") w.root.clear();
    if (!w.into.empty() || !w.out_of.empty()) {
        if (auto done = w.into.empty() ? out_of(w.out_of == "/" ? "" : w.out_of) : into(w.into == "/" ? "" : w.into); !done) return complain(done.error());
        return 0;
    }
    if (!w.programs.empty()) return w.back ? programs_back(w.programs == "/" ? "" : w.programs) : programs(w.programs == "/" ? "" : w.programs);
    if (w.every) return w.back ? every(w) : complain(Error{"--every-home goes with --back", 0});
    while (w.home.size() > 1 && w.home.ends_with('/')) w.home.pop_back();
    if (!w.home.starts_with('/') || w.home == "/" || !is_folder(w.home)) return complain(Error{"there is no home folder", 0});
    // The paths are compared: without the links on the way to the home.
    w.home = real_path(w.home);
    if (::geteuid() == 0 && status(w.home) && status(w.home)->st_uid != 0) return complain(Error{"run it as the owner of the home", 0});
    if (w.report) {
        const std::string text = text_of(Journal::place(w.home) + "/report.txt");
        say(text.empty() ? "This home was not moved.\n" : text);
        return 0;
    }
    if (w.look) return wanted(w.home, w.root) ? 0 : 1;
    if (w.tell) return tell(w);
    return w.back ? back(w) : move(w);
}
}

int main(int count, char **arguments) {
    ::signal(SIGPIPE, SIG_IGN);
    try { return work({arguments, static_cast<std::size_t>(count)}); }
    catch (const Error &error) { return complain(error); }
    catch (const std::exception &error) { return complain(Error{error.what(), 0}); }
}
