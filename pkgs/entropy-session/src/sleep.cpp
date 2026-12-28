// Author: etonedemid
// The lock before sleep. logind waits with every sleep until the last "delay" is given back, for up to 15 seconds (InhibitDelayMaxSec). We
// hold one, and systemd holds a second end of it (the unit's FileDescriptorStoreMax): when this program is killed, at whatever moment,
// logind goes on waiting, the next start sees that a sleep is being prepared, locks, and only then lets go.
// A program of its own beside the service, so that nothing in there can hold it up. All it does itself is wait; the lock is the work of
// entropy-system-sleep-lock, which ends when the screen is locked or its time is over.
#include "helper.hpp"
#include <systemd/sd-daemon.h>

namespace entropy::session {
namespace {

constexpr int ends_quickly = 5, within = 20;    // so many starts in so many seconds: the script takes over
// What systemd holds for us goes by two names in turn, so that the next is there before the last one goes.
const std::string one_name = "sleep", other_name = "sleep2";

std::vector<Fd> stored() {
    int n = sd_listen_fds(1);
    std::vector<Fd> out;
    for (int i = 0; i < n; ++i) out.emplace_back(SD_LISTEN_FDS_START + i);
    return out;
}
// FDPOLL=0: when logind itself starts anew the other end closes for a moment, and systemd shall keep ours.
void store(const Fd &fd, const std::string &name) {
    std::array<int, 1> one{fd.get()};
    (void)sd_pid_notify_with_fds(0, 0, ("FDSTORE=1\nFDPOLL=0\nFDNAME=" + name).c_str(), one.data(), one.size());
}
void forget(const std::string &name) { (void)sd_notify(0, ("FDSTOREREMOVE=1\nFDNAME=" + name).c_str()); }
void forget_all() { forget(one_name); forget(other_name); }

void lock() {
    auto done = run({.words = {environment("ENTROPY_PATH") + "/bin/entropy-system-sleep-lock"}, .time = ms(20000), .complain = true});
    if (!done) log(done.error().text);
}

bool too_often() {
    std::string file = state_folder() + "/sleep-starts", text = text_of(file, 4096), kept;
    timespec t{};
    ::clock_gettime(CLOCK_BOOTTIME, &t);
    int n = 1;
    for (std::string_view line : lines(text)) if (auto at = number<long long>(line); at && *at <= t.tv_sec && t.tv_sec - *at < within) { (kept += line) += '\n'; ++n; }
    (void)write_file(file, kept + std::to_string(t.tv_sec) + "\n");
    return n > ends_quickly;
}

bool preparing(const Bus &bus) {
    auto answer = bus.ask(get_property(bus, logind, "PreparingForSleep"), ms(5000));
    if (!answer) return false;
    Reader r = answer->read();
    return r.into('v', "b") && r.flag();
}

}

// The script knows nothing of what systemd holds for us, and logind would wait for that in vain at every sleep.
int sleep_by_script() {
    if (std::vector<Fd> old = stored(); !old.empty()) {
        if (auto bus = Bus::open(true); !bus || preparing(*bus)) lock();
        forget_all();
    }
    auto command = old_command(*std::ranges::find(names, "sleep", &Name::word));
    auto argv = detail::pointers(command);
    ::execv(argv.front(), argv.data());
    log("cannot start " + command.front());
    return 127;
}

int sleep_monitor() {
    if (too_often()) {
        log("the lock before sleep ended " + std::to_string(ends_quickly) + " times in a row; the script takes over");
        return sleep_by_script();
    }
    std::string name = environment("LISTEN_FDNAMES").contains(other_name) ? other_name : one_name;
    std::vector<Fd> old = stored();
    auto bus = Bus::open(true);
    if (!bus) return log(bus.error().text), 1;

    // First to hear of it, then to ask how things stand: nothing falls between the two.
    enum class News { none, sleep, wake, new_logind };
    News news = News::none;
    auto told = [](sd_bus_message *m, void *to, sd_bus_error *) { *static_cast<News *>(to) = Reader(m).flag() ? News::sleep : News::wake; return 0; };
    auto owned = [](sd_bus_message *m, void *to, sd_bus_error *) {
        Reader r(m);
        r.text();
        r.text();
        if (!r.text().empty()) *static_cast<News *>(to) = News::new_logind;
        return 0;
    };
    std::string rule = "type='signal',sender='" + logind.name + "',path='" + logind.path + "',interface='" + logind.interface + "',member='PrepareForSleep'";
    std::string changes = "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" + logind.name + "'";
    if (sd_bus_add_match(bus->get(), nullptr, rule.c_str(), told, &news) < 0 || sd_bus_add_match(bus->get(), nullptr, changes.c_str(), owned, &news) < 0) return log("logind cannot be heard"), 1;

    Fd held;
    // A new one first, then away with what was there. logind refuses it while a sleep is being prepared.
    auto hold = [&] {
        auto answer = bus->ask(inhibit(*bus, "sleep", "Lock screen before suspend", "delay"), ms(10000));
        if (!answer) return log("the sleep cannot be held up: " + answer.error().text), false;
        Fd fresh = descriptor(answer->get());
        if (!fresh) return false;
        std::string last = std::exchange(name, name == one_name ? other_name : one_name);
        store(fresh, name);
        forget(last);
        held = std::move(fresh);
        old.clear();
        return true;
    };
    auto lock_and_let_go = [&] {
        lock();
        forget_all();
        held.reset();
        old.clear();
    };

    if (!hold()) {
        if (!preparing(*bus)) return 1;     // what systemd holds for us stays
        lock_and_let_go();
    }
    for (;;) {
        news = News::none;
        int got = sd_bus_process(bus->get(), nullptr);
        if (got < 0) return log("the system bus is gone"), 1;
        // One message at a time: what this one said is dealt with before the next.
        if (news == News::sleep) lock_and_let_go();
        else if (news != News::none && !hold() && !preparing(*bus)) return 1;
        if (!got && sd_bus_wait(bus->get(), UINT64_MAX) < 0 && errno != EINTR) return 1;
    }
}

}
