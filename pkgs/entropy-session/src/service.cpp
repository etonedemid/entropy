// Author: etonedemid
// The service: it starts the helpers, hands the shell its lines, and sees to it that one that fails takes nobody with it.
#include "helper.hpp"
#include "door.hpp"
#include <entropy/hypr.hpp>
#include <atomic>
#include <deque>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <systemd/sd-daemon.h>

namespace entropy::session {
namespace {

// Signals end the loop the usual way. The handler may only write a number.
std::atomic<int> told_to_end{-1};
void on_signal(int) {
    int kept = errno;
    std::uint64_t one = 1;
    if (int fd = told_to_end.load(); fd >= 0) (void)!::write(fd, &one, sizeof one);
    errno = kept;
}

using Maker = std::unique_ptr<Helper> (*)(Service &);
struct Part {
    const Name *name = nullptr;
    Maker make = nullptr;
    std::unique_ptr<Helper> helper;
    Fd lock;
    Job script;             // the old one, where that does the work
    Source again;
    ms pause{5000};
};

class Here final : public Service {
    // For whoever calls back in the program's own name.
    class Self final : public Place {
        void enter() noexcept override {}
        void leave() noexcept override {}
        void broke(const char *why) noexcept override { log(why); }
    } self;
    std::array<Part, 5> parts;
    std::map<std::string, Fd> store;
    std::string folder = state_folder();
    Fd note, ending;            // who is at work: one letter in a file, read by the next start
    char at_work = '-';
    Source end_asked, repair, lid_later, switched, look_again;
    Slot asked;
    ms look_pause{};
    Job shell;
    std::vector<std::pair<Part *, std::string>> broken;
    std::optional<Door> door;

    static constexpr int most_deaths = 3, within = 300;

    void write_note(char who) noexcept {
        if (who == at_work || !note) return;
        at_work = who;
        (void)!::pwrite(note.get(), &who, 1, 0);
    }
    // How often the program died under this helper's hands lately. DIED: just now once more.
    int deaths(char who, bool died) {
        std::string file = folder + "/deaths", text = text_of(file, 1U << 16U), kept;
        timespec t{};
        ::clock_gettime(CLOCK_BOOTTIME, &t);
        int n = 0;
        if (died) text += std::string(1, who) + " " + std::to_string(t.tv_sec) + "\n";
        for (std::string_view line : lines(text)) {
            auto at = line.size() > 2 ? number<long long>(line.substr(2)) : std::nullopt;
            if (!at || *at > t.tv_sec || t.tv_sec - *at > within) continue;
            (kept += line) += '\n';
            n += line.front() == who;
        }
        if (died) (void)write_file(file, kept);
        return n;
    }
    // The last start left its letter when it was ended by force.
    void look_back() {
        std::string file = folder + "/at-work", was = text_of(file, 16);
        note = Fd(open_raw(AT_FDCWD, file, O_RDWR | O_CREAT | O_NOFOLLOW, 0600));
        (void)!::pwrite(note.get(), "-", 1, 0);
        if (was.empty() || was.front() == '-') return;
        for (const Part &p : parts) if (p.helper && p.helper->mark() == was.front()) log("the last run ended at work for \"" + std::string(p.name->word) + "\"");
        (void)deaths(was.front(), true);
    }

    static bool by_shell(const Part &part) { return part.name->script.ends_with(".py"); }
    // Only one of a kind runs, whoever started it. Without a place for the lock there is nobody to ask, and the work comes first.
    static bool taken(Fd &lock, const std::string &path) {
        lock = Fd(open_raw(AT_FDCWD, path, O_RDWR | O_CREAT, 0600));
        return lock && ::flock(lock.get(), LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    }
    // The script holds the lid by a unit of its own. It gets the time for that first: a shut lid that nobody holds is a computer asleep.
    void lid_goes() { lid_later = loop.after(self, ms(5000), [this] { if (!parts[0].helper) keep("lid", nullptr); }); }
    // The older switch for crash notices is for its own unit, which does not run here.
    bool wanted(Part &part) {
        if (part.name->word != "crashes") return true;
        std::string toggles = state_home() + "/toggles", off = "crash-capture-off";
        if (!switched && make_folders(toggles)) switched = loop.changes(self, toggles, IN_CREATE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE, [this, &part, off](std::uint32_t, const std::string &name) {
            if (name != off || part.helper) return;
            part.script.stop();
            old_one(part);
        });
        return !is_file(toggles + "/" + off);
    }
    void old_one(Part &part) {
        part.helper.reset();
        std::string word(part.name->word);
        if (!old_wanted(word)) (void)write_file(folder + "/" + word + ".script", "");       // for `entropy-session status`
        if (by_shell(part)) { if (door) door->leave(word); return; }       // the shell starts that one itself
        if (word == "screens") lid_goes();
        if (!wanted(part)) return;
        log("a script does the work of \"" + word + "\"");
        part.script.start(loop, self, {.words = old_command(*part.name), .time = ms(0), .complain = true, .limit = 0}, [this, &part](int code, const std::string &) {
            log(std::string(part.name->script) + " ended with " + std::to_string(code));
            if (part.name->word == "screens" && !hyprland_lives()) hyprland_ended();
            part.again = loop.after(self, ms(5000), [this, &part] { old_one(part); });
        });
    }
    void start(Part &part) {
        std::string word(part.name->word);
        if (!part.helper) part.helper = part.make(*this);
        (void)::unlink((folder + "/" + word + ".script").c_str());
        if (taken(part.lock, folder + "/" + word + ".lock")) {
            if (part.pause == ms(5000)) log("\"" + word + "\" is at work already, outside the service");
            part.helper.reset();
            if (door) door->leave(word);
            return later(part);     // that one may end
        }
        if (deaths(part.helper->mark(), false) >= most_deaths) { log("\"" + word + "\" ended the program " + std::to_string(most_deaths) + " times"); return old_one(part); }
        Result<> done;
        part.helper->run([&] { done = part.helper->start(); });
        if (done) { part.pause = ms(5000); return; }
        log("\"" + word + "\" does not run: " + done.error().text);
        part.helper.reset();
        if (door) door->leave(word);
        if (word == "screens" && !hyprland_lives()) hyprland_ended();
        later(part);        // what it needs may come
    }
    void later(Part &part) {
        part.again = loop.after(self, part.pause, [this, &part] { start(part); });
        part.pause = std::min(part.pause * 2, ms(300000));
    }

    static bool hyprland_lives() { return connect_unix(hyprland_folder() + "/.socket2.sock", Deadline(ms(200))).has_value(); }
    void screens_anew() {
        Part &part = parts[0];
        part.again.reset();
        part.script.stop();
        part.helper.reset();
        part.pause = ms(5000);
        old_wanted(part.name->word) ? old_one(part) : start(part);
    }
    // A Hyprland that crashed is started anew by its watchdog, in the same session and under another name. It tells that name to systemd.
    void look_for_hyprland() {
        // It lets go of listeners that do not keep up, and lives on.
        if (hyprland_lives()) { look_again.reset(); return screens_anew(); }
        look_again = loop.after(self, look_pause, [this] { look_for_hyprland(); });
        look_pause = ms(1000);
        if (!need(false)) return;
        Message call = get_property(session, systemd, "Environment");
        asked = session.ask(self, call, ms(5000), [this](const Reply &answer) {
            Reader r(answer.m);
            std::map<std::string, std::string> around;
            if (answer.error.empty() && r.into('v', "as") && r.into('a', "s")) while (r.more()) {
                std::string one = r.text();
                for (const char *name : {"HYPRLAND_INSTANCE_SIGNATURE", "WAYLAND_DISPLAY", "DISPLAY"}) if (one.starts_with(std::string(name) + "=")) around[name] = one.substr(one.find('=') + 1);
            }
            const std::string &name = around["HYPRLAND_INSTANCE_SIGNATURE"];
            if (name.empty() || name.contains('/') || name == environment("HYPRLAND_INSTANCE_SIGNATURE") || !exists(runtime() + "/hypr/" + name + "/.socket2.sock")) return;
            for (const auto &[variable, value] : around) (void)::setenv(variable.c_str(), value.c_str(), 1);
            look_again.reset();
            follow_hyprland();
        });
    }
    void follow_hyprland() {
        log("Hyprland is back");
        for (Part &p : parts) if (p.helper) p.helper->run([&p] { p.helper->renamed(); });
        screens_anew();
        // The lock before sleep knows the old name too. systemd keeps its hold on the sleep meanwhile.
        asked = session.ask(self, session.call(systemd, "TryRestartUnit", false).text("entropy-sleep-lock.service").text("replace"), ms(5000), [](const Reply &) {});
        shell.start(loop, self, chore({"shell"}, ms(120000)), [](int code, const std::string &) { if (code) log("the shell could not be started again"); });
    }

public:
    using Service::Service;
    void hyprland_ended() override {
        if (look_again) return;
        look_pause = ms(500);
        look_again = loop.after(self, look_pause, [this] { look_for_hyprland(); });
    }
    void enter(const Helper &who) noexcept override { write_note(who.mark()); }
    void leave() noexcept override { write_note('-'); }
    // It is let go outside its own callback, and the script takes its place.
    void broke(Helper &who, const std::string &why) noexcept override {
        log("\"" + std::string(who.name().word) + "\" failed: " + why);
        if (alone) return loop.end(1);
        for (Part &p : parts) if (p.helper.get() == &who) broken.emplace_back(&p, why);
        repair = loop.after(self, ms(0), [this] { for (auto &[part, reason] : std::exchange(broken, {})) if (part->helper) old_one(*part); });
    }
    void keep(const std::string &name, const Fd *fd) override {
        if (!fd) {
            store.erase(name);
            (void)sd_notify(0, ("FDSTOREREMOVE=1\nFDNAME=" + name).c_str());
            return;
        }
        Fd own(::fcntl(fd->get(), F_DUPFD_CLOEXEC, 3));
        std::array<int, 1> one{own.get()};
        (void)sd_pid_notify_with_fds(0, 0, ("FDSTORE=1\nFDPOLL=0\nFDNAME=" + name).c_str(), one.data(), one.size());
        store[name] = std::move(own);
    }
    Fd kept(const std::string &name) override {
        auto found = store.extract(name);
        return found.empty() ? Fd() : std::move(found.mapped());
    }

    int ready() {
        if (!loop) return log("no event loop"), 1;
        ending = Fd(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        told_to_end = ending.get();
        end_asked = loop.when(self, ending.get(), EPOLLIN, [this](std::uint32_t) { loop.end(0); });
        struct sigaction act{};
        act.sa_handler = on_signal;
        act.sa_flags = SA_RESTART;
        for (int s : {SIGTERM, SIGINT, SIGHUP}) ::sigaction(s, &act, nullptr);
        ::signal(SIGPIPE, SIG_IGN);
        return -1;
    }
    int all() {
        if (int no = ready(); no >= 0) return no;
        Fd listening = passed();
        // Started by hand beside the service, it would take the shell's socket away.
        if (!listening && connect_unix(runtime() + "/entropy/session.sock", Deadline(ms(500)))) return log("entropy-session.service is at work already"), 1;
        constexpr std::array<Maker, 5> makers{&screens, &drives, &crashes, &saver, &input};
        constexpr std::array<std::size_t, 5> which{0, 4, 5, 7, 8};
        for (std::size_t i = 0; i < parts.size(); ++i) { parts.at(i).name = &names.at(which.at(i)); parts.at(i).make = makers.at(i); parts.at(i).helper = makers.at(i)(*this); }
        look_back();
        door.emplace(loop, self, std::move(listening), [this](const std::string &word) -> Helper * {
            for (Part &p : parts) if (p.name->word == word && by_shell(p)) return p.helper.get();
            return nullptr;
        });
        tell = [this](Helper &who, const std::string &line) { door->tell(std::string(who.name().word), line); };
        for (Part &p : parts) {
            if (!old_wanted(p.name->word)) start(p);
            else old_one(p);
        }
        // The lid is only ours while the screens are.
        if (!parts[0].helper) lid_goes();
        int code = loop.run();
        if (code >= 0) write_note('-');
        return code < 0 ? 1 : code;
    }
    // One helper for whoever started it. The two for the shell speak on standard output and end with standard input.
    int one(const Name &name, Maker make) {
        alone = true;
        if (int no = ready(); no >= 0) return no;
        bool lines_wanted = name.script.ends_with(".py");
        if (!lines_wanted) {
            if (taken(parts[0].lock, folder + "/" + std::string(name.word) + ".lock")) return log("entropy-session.service does that already"), 0;
        }
        parts[0].name = &name;
        parts[0].helper = make(*this);
        Helper &helper = *parts[0].helper;
        std::string heard;
        Source from;
        tell = [this](Helper &, const std::string &line) { if (!write_all(STDOUT_FILENO, line + "\n", "the shell")) { unheard = true; loop.end(0); } };
        if (lines_wanted) from = loop.when(self, STDIN_FILENO, EPOLLIN | EPOLLHUP | EPOLLERR, [&](std::uint32_t) {
            std::array<char, 4096> buffer;
            ssize_t got = ::read(STDIN_FILENO, buffer.data(), buffer.size());
            if (got < 0 && errno == EINTR) return;
            if (got <= 0) return loop.end(0);
            take_lines(heard, std::string_view(buffer.data(), static_cast<std::size_t>(got)), [&](const std::string &line) { helper.run([&] { helper.heard(line); }); });
        });
        Result<> done;
        helper.run([&] { done = helper.start(); });
        if (!done) return log(done.error().text), name.word == "saver" && !session ? 78 : 1;       // 78: the shell does not try again without a bus
        int code = loop.run();
        return code < 0 ? 1 : code;
    }

private:
    // What systemd hands over: the socket the shell knocks at, and what was kept over the restart.
    Fd passed() {
        char **raw = nullptr;
        int n = sd_listen_fds_with_names(1, &raw);
        Fd listening;
        std::unique_ptr<char *, With<std::free>> owned(raw);
        char **at = raw;
        for (int i = 0; i < n; ++i, at = std::next(at)) {
            std::unique_ptr<char, With<std::free>> name(*at);
            Fd fd(SD_LISTEN_FDS_START + i);
            if (std::string word = known(name.get()); word == "entropy-session.socket") listening = std::move(fd);
            else store[word] = std::move(fd);
        }
        return listening;
    }
};

}

int serve() { return Here().all(); }

int in_front(std::string_view word) {
    constexpr std::array<std::pair<std::string_view, Maker>, 5> makers{{{"screens", &screens}, {"drives", &drives}, {"crashes", &crashes}, {"saver", &saver}, {"input", &input}}};
    auto found = std::ranges::find(makers, word, [](const auto &m) { return m.first; });
    return found == makers.end() ? 2 : Here().one(*std::ranges::find(names, word, &Name::word), found->second);
}

}
