// Author: etonedemid
// entropy-relay PROGRAM [WORDS]: runs the program that loads the graphics drivers, and nobody who uses the console waits for it.
//
// A driver keeps the console to itself while it takes the screen over (the kernel's console lock); NVIDIA's does so for as long as its
// card starts, a second and a half. Meanwhile every open of /dev/console waits, and so does a look at the list of consoles. systemd
// writes its start-up lines itself and one of its generators reads that list, so the one that starts everything else stood still.
//
// Here a terminal of our own lies over /dev/console until PROGRAM is through, and a copy over the list. What is written there goes on to
// the console as soon as that takes it and somebody can see it: the same lines in the same order. Two processes, and each takes the detour
// away when the other is gone. Whatever does not work leaves things as they are without us: PROGRAM runs in any case.
// A service without a network has a /sys of its own; one that starts meanwhile keeps the copy of the list there. It says the same.
#include <entropy/files.hpp>
#include <entropy/run.hpp>
#include <atomic>
#include <condition_variable>
#include <linux/major.h>
#include <linux/mount.h>
#include <mutex>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/sysmacros.h>
#include <termios.h>
#include <thread>

namespace {

using namespace entropy;
using namespace std::chrono_literals;

const std::string console = "/dev/console", consoles = "/sys/class/tty/console/active", folder = "/run/entropy", copy = folder + "/consoles", lock = folder + "/relay.lock";
constexpr auto longest = 20s;       // a driver that takes longer hangs: then the console is what it was
constexpr std::size_t most = 1U << 20U;             // what waits for the console; who writes more than that waits as well
constexpr std::size_t at_once = 2048;               // the kernel lets others write between two such parts of one write

// -- the kernel's calls that take varargs, in one place each
int tell(const Fd &fd, unsigned long what, unsigned &value) { return ::ioctl(fd.get(), what, &value); }
int size(const Fd &fd, unsigned long what, winsize &value) { return ::ioctl(fd.get(), what, &value); }

bool readable(const Fd &fd, int ms) {
    pollfd ends{fd.get(), POLLIN, 0};
    return ::poll(&ends, 1, ms) > 0;
}

// The two things that lie over others, and how they go again.
void lift() {
    for (const std::string &path : {console, consoles}) ::umount2(path.c_str(), MNT_DETACH);
}
bool lies_over(const Fd &what, const std::string &path) {
    const Fd tree(static_cast<int>(::syscall(SYS_open_tree, what.get(), "", static_cast<unsigned>(AT_EMPTY_PATH) | OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC)));
    return tree && !::syscall(SYS_move_mount, tree.get(), "", AT_FDCWD, path.c_str(), MOVE_MOUNT_F_EMPTY_PATH);
}

// The kernel's console for a time without any screen: its "bind" says 1 while that one has the text. "" where there is none.
std::string without_screen() {
    const std::string all = "/sys/class/vtconsole";
    for (const auto &one : entries(all, 64)) if (text_of(all + "/" + one.name + "/name", 256).contains("dummy")) return all + "/" + one.name + "/bind";
    return {};
}

// What is on its way to the console. A thread of its own writes it there: a driver may have the console for seconds, and who writes a
// line must not wait for that. Whole lines: others write to the console too, and one of theirs inside a color's code would break it.
class Lines {
    const Fd &real;
    const std::string nowhere = without_screen();
    std::mutex door;
    std::condition_variable news, end;
    std::string waiting;
    std::atomic<bool> last = false;
    bool over = false;
    std::thread hand{[this] { write(); }};

    // Between two drivers the text is on no screen, and there are more rows than on one. A few lines more there, and it ends below the
    // last row of the screen to come: the kernel then keeps the empty rows under it, and the log has a hole. So none is written there.
    // One line at a time, as the change can come while a write waits for the driver.
    void pass(std::string_view part) const {
        while (!part.empty()) {
            while (!last && !nowhere.empty() && text_of(nowhere, 16).starts_with('1')) std::this_thread::sleep_for(5ms);
            const std::string_view line = part.substr(0, std::min(part.find('\n'), at_once - 1) + 1);
            (void)write_all(real, line, "the console");
            part.remove_prefix(line.size());
        }
    }
    void write() {
        for (std::unique_lock guard(door);;) {
            news.wait(guard, [&] { return last || !waiting.empty(); });
            if (waiting.empty()) { over = true; end.notify_all(); return; }
            // The end of a line gets a moment to come.
            if (!last && !waiting.contains('\n')) news.wait_for(guard, 20ms, [&] { return last || waiting.contains('\n'); });
            const std::size_t cut = std::min(waiting.rfind('\n'), waiting.size() - 1) + 1;
            const std::string part = waiting.substr(0, cut);
            waiting.erase(0, cut);
            guard.unlock();
            pass(part);
            guard.lock();
        }
    }
public:
    explicit Lines(const Fd &to) : real(to) {}
    ~Lines() { finish(0ms); hand.join(); }
    Lines(const Lines &) = delete;
    Lines &operator=(const Lines &) = delete;
    void put(std::string_view more) { const std::lock_guard guard(door); waiting += more; news.notify_all(); }
    bool room() { const std::lock_guard guard(door); return waiting.size() < most; }
    // Everything goes out now. Waits TIME for it at the most.
    void finish(std::chrono::milliseconds time) {
        std::unique_lock guard(door);
        last = true;
        news.notify_all();
        end.wait_for(guard, time, [&] { return over; });
    }
};

struct Detour {
    Fd real, reads, writes;     // the console, and the two ends of the terminal that lies over it

    static std::optional<Detour> make() {
        Detour d;
        // The virtual terminal behind /dev/console, by its own name. It stays open here: the first open of one waits for the lock too.
        const Fd front(open_raw(AT_FDCWD, console, O_RDWR | O_NOCTTY));
        unsigned device = 0;
        if (!front || tell(front, TIOCGDEV, device) || major(device) != TTY_MAJOR || minor(device) > 63) return std::nullopt;
        d.real = Fd(open_raw(AT_FDCWD, "/dev/tty" + std::to_string(minor(device)), O_RDWR | O_NOCTTY));
        // A file system of terminals that is mounted nowhere: this early there is no /dev/pts.
        const Fd kind(static_cast<int>(::syscall(SYS_fsopen, "devpts", FSOPEN_CLOEXEC)));
        if (!d.real || !kind || ::syscall(SYS_fsconfig, kind.get(), FSCONFIG_SET_STRING, "ptmxmode", "0600", 0) || ::syscall(SYS_fsconfig, kind.get(), FSCONFIG_CMD_CREATE, nullptr, nullptr, 0)) return std::nullopt;
        const Fd terminals(static_cast<int>(::syscall(SYS_fsmount, kind.get(), FSMOUNT_CLOEXEC, 0)));
        if (!terminals) return std::nullopt;
        d.reads = Fd(open_raw(terminals.get(), "ptmx", O_RDWR | O_NOCTTY));
        if (unsigned locked = 0; !d.reads || tell(d.reads, TIOCSPTLCK, locked)) return std::nullopt;
        d.writes = Fd(::ioctl(d.reads.get(), TIOCGPTPEER, O_RDWR | O_NOCTTY | O_CLOEXEC));
        termios how{};
        if (!d.writes || ::tcgetattr(d.writes.get(), &how)) return std::nullopt;
        how.c_oflag &= ~static_cast<tcflag_t>(OPOST);       // the console adds what the end of a line needs
        if (::tcsetattr(d.writes.get(), TCSANOW, &how) || ::fchmod(d.writes.get(), 0600)) return std::nullopt;
        d.resize();
        // The list first: with a copy of it alone nothing is lost, and it goes with the rest.
        const std::string list = text_of(consoles, 4096);
        if (list.empty() || !write_file(copy, list) || ::mount(copy.c_str(), consoles.c_str(), nullptr, MS_BIND, nullptr)) return std::nullopt;
        if (!lies_over(d.writes, console)) { lift(); return std::nullopt; }
        return d;
    }
    void resize() const {
        winsize now{}, had{};
        if (!size(real, TIOCGWINSZ, now) && !size(reads, TIOCGWINSZ, had) && (now.ws_row != had.ws_row || now.ws_col != had.ws_col)) (void)size(reads, TIOCSWINSZ, now);
    }
    // What was written meanwhile. Nothing: nobody has the terminal any more.
    [[nodiscard]] std::string heard() const {
        std::array<char, 4096> part{};
        ssize_t n;
        do n = ::read(reads.get(), part.data(), part.size()); while (n < 0 && errno == EINTR);
        resize();
        return n > 0 ? std::string(part.data(), static_cast<std::size_t>(n)) : std::string();
    }
    [[nodiscard]] bool pass_on() const {
        const std::string part = heard();
        return !part.empty() && write_all(real, part, "the console");
    }
    // Until WORD's other end is closed: PROGRAM is through, or our first process is gone.
    void carry(const Fd &word, Fd held) {
        {
            Lines lines(real);
            for (const Deadline end(longest); !end.over();) {
                const bool room = lines.room();
                std::array<pollfd, 2> ends{pollfd{room ? reads.get() : -1, POLLIN, 0}, pollfd{word.get(), POLLIN, 0}};
                if (::poll(ends.data(), ends.size(), room ? end.left() : std::min(end.left(), 20)) < 0 && errno != EINTR) break;
                if (ends[0].revents) lines.put(heard());
                else if (ends[1].revents) break;
            }
            // What came before that stands on the console before anybody writes there himself, where the console takes it.
            while (readable(reads, 0)) lines.put(heard());
            lines.finish(500ms);
            lift();
        }
        while (readable(reads, 0) && pass_on()) {}
        held.reset();
        writes.reset();
        for (;;) {
            if (!readable(reads, 100)) return converse();
            if (!pass_on()) return;
        }
    }
    // Somebody opened the console during the detour and keeps it. A shell, or a question for a password, has it as the terminal of its
    // session, and gets the keys as well. A service that only writes there gets none: they are for the login prompt.
    void converse() const {
        termios had{}, raw{};
        bool listens = false;
        auto listen = [&](bool wanted) {
            if (wanted == listens) return;
            termios now{};
            if (::tcgetattr(real.get(), &now)) return;
            if (wanted) {
                had = raw = now;
                ::cfmakeraw(&raw);
                raw.c_oflag = now.c_oflag;      // others go on writing lines there
                ::tcsetattr(real.get(), TCSANOW, &raw);
            } else if (now.c_lflag == raw.c_lflag && now.c_iflag == raw.c_iflag) ::tcsetattr(real.get(), TCSANOW, &had);     // else it is somebody else's by now
            listens = wanted;
        };
        std::array<char, 256> keys{};
        for (const Deadline early(5s);;) {
            listen(::tcgetsid(reads.get()) > 0);
            std::array<pollfd, 2> ends{pollfd{reads.get(), POLLIN, 0}, pollfd{listens ? real.get() : -1, POLLIN, 0}};
            if (::poll(ends.data(), ends.size(), listens || early.over() ? -1 : 50) < 0 && errno != EINTR) break;
            if (ends[0].revents && !pass_on()) break;
            if (!ends[1].revents || ::tcgetsid(reads.get()) <= 0) continue;
            const ssize_t n = ::read(real.get(), keys.data(), keys.size());
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0 || !write_all(reads, {keys.data(), static_cast<std::size_t>(n)}, "the terminal")) break;
        }
        listen(false);
    }
};

bool taken(const Fd &file) { return !::flock(file.get(), LOCK_EX | LOCK_NB); }

// PROGRAM's exit code. MEANWHILE is asked now and then.
template <class Meanwhile> int finish(Result<Child> &program, Meanwhile meanwhile) {
    if (!program) { (void)write_all(2, "entropy-relay: " + program.error().text + "\n", "the error"); return 127; }
    for (;;) {
        if (auto code = program->wait(Deadline(250ms))) return *code;
        meanwhile();
    }
}

int run_beside(const Command &command) {
    Fd held;
    if (make_folders(folder)) held = Fd(open_raw(AT_FDCWD, lock, O_RDWR | O_CREAT, 0600));
    Fd ours(held ? open_raw(AT_FDCWD, lock, O_RDWR) : -1);
    std::array<int, 2> ends{-1, -1};
    // One detour is enough for all: who comes second waits below until the first has taken it away.
    if (held && ours && taken(held) && !::pipe2(ends.data(), O_CLOEXEC)) {
        const Fd hears(ends[0]);
        Fd says(ends[1]);
        if (auto detour = Detour::make()) {
            const pid_t second = ::fork();
            if (!second) {
                says.reset();
                ours.reset();
                try { detour->carry(hears, std::move(held)); } catch (const std::exception &) { lift(); }
                ::_exit(0);
            }
            held.reset();
            if (second < 0) lift();
            detour.reset();
            auto program = start(command);
            bool over = second < 0;
            const Deadline end_of_all(longest + 1s);
            auto gone = [&] { if (!over && (taken(ours) || end_of_all.over())) { over = true; lift(); } };
            const int code = finish(program, gone);
            says.reset();
            for (const Deadline end(2s); gone(), !over && !end.over();) std::this_thread::sleep_for(2ms);
            if (!over) lift();
            return code;
        }
    }
    held.reset();
    auto program = start(command);
    const int code = finish(program, [] {});
    for (const Deadline end(2s); ours && !taken(ours) && !end.over();) std::this_thread::sleep_for(2ms);
    return code;
}

}

int main(int argc, char **argv) {
    const std::span given(argv, static_cast<std::size_t>(argc));
    if (given.size() < 2) { (void)write_all(2, "usage: entropy-relay PROGRAM [WORDS]\n", "the error"); return 2; }
    Command command;
    for (const char *word : given.subspan(1)) command.words.emplace_back(word);
    command.complain = true;
    try { return run_beside(command); } catch (const std::exception &e) { (void)write_all(2, "entropy-relay: " + std::string(e.what()) + "\n", "the error"); }
    lift();
    return 1;
}
