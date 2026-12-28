// Author: etonedemid
// The one loop everything waits in, over libsystemd's sd-event and sd-bus. What is asked for here is held by the object that is
// returned: when that goes, nobody is called any more. A callback may let go of the very object that calls it.
#pragma once
#include <entropy/error.hpp>
#include <entropy/files.hpp>
#include <entropy/owned.hpp>
#include <entropy/text.hpp>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

namespace entropy::session {

using ms = std::chrono::milliseconds;
constexpr std::uint64_t in_us(ms time) { return static_cast<std::uint64_t>(std::max<ms::rep>(time.count(), 0)) * 1000; }

inline std::string known(const char *text) { return text ? std::string(text) : std::string(); }

template <auto Free> struct With {
    template <class T> void operator()(T *what) const { Free(what); }
};

// Where a callback belongs. A helper's name is noted before its code runs, so that the next start knows who ended the program;
// and what its code throws ends that helper and nobody else.
class Place {
public:
    virtual ~Place() = default;
    template <class F> void run(F &&work) noexcept {
        enter();
        try { work(); }
        catch (const std::exception &error) { broke(error.what()); }
        catch (...) { broke("it threw something"); }
        leave();
    }
protected:
    Place() = default;
    Place(const Place &) = default;
    Place &operator=(const Place &) = default;
private:
    virtual void enter() noexcept = 0;
    virtual void leave() noexcept = 0;
    virtual void broke(const char *why) noexcept = 0;
};

// A callback that C holds by its address. It lives as long as somebody here has it, and through its own call.
template <class... Args> struct Held : std::enable_shared_from_this<Held<Args...>> {
    Place &place;
    std::function<void(Args...)> then;
    Held(Place &where, std::function<void(Args...)> what) : place(where), then(std::move(what)) {}
    static void call(void *address, Args... args) {
        auto me = static_cast<Held *>(address)->shared_from_this();
        me->place.run([&] { me->then(args...); });
    }
};

// Something of the loop's or a bus's that calls back.
template <class Raw, auto Free> class Hold {
    std::shared_ptr<void> held;
    std::unique_ptr<Raw, With<Free>> raw;       // goes first
public:
    Hold() = default;
    Hold(Raw *from, std::shared_ptr<void> callback) : held(std::move(callback)), raw(from) {}
    explicit operator bool() const { return static_cast<bool>(raw); }
    Raw *get() const { return raw.get(); }
    void reset() { raw.reset(); held.reset(); }
};
using Source = Hold<sd_event_source, sd_event_source_disable_unref>;
using Slot = Hold<sd_bus_slot, sd_bus_slot_unref>;

class Loop {
    std::unique_ptr<sd_event, With<sd_event_unref>> event;
public:
    Loop() {
        sd_event *made = nullptr;
        if (sd_event_new(&made) >= 0) event.reset(made);
    }
    explicit operator bool() const { return static_cast<bool>(event); }
    sd_event *get() const { return event.get(); }
    int run() { return sd_event_loop(event.get()); }
    void end(int code) { (void)sd_event_exit(event.get(), code); }

    // Once, after TIME. It may come up to a tenth late, so that several can come together.
    Source after(Place &place, ms time, std::function<void()> then) {
        auto held = std::make_shared<Held<>>(place, std::move(then));
        sd_event_source *made = nullptr;
        auto called = [](sd_event_source *, std::uint64_t, void *to) { Held<>::call(to); return 0; };
        if (sd_event_add_time_relative(event.get(), &made, CLOCK_MONOTONIC, in_us(time), in_us(time) / 10 + 1, called, held.get()) < 0) return {};
        return {made, std::move(held)};
    }
    // Every time that FD has one of WHAT.
    Source when(Place &place, int fd, std::uint32_t what, std::function<void(std::uint32_t)> then) {
        auto held = std::make_shared<Held<std::uint32_t>>(place, std::move(then));
        sd_event_source *made = nullptr;
        auto called = [](sd_event_source *, int, std::uint32_t got, void *to) { Held<std::uint32_t>::call(to, got); return 0; };
        if (sd_event_add_io(event.get(), &made, fd, what, called, held.get()) < 0) return {};
        return {made, std::move(held)};
    }
    // What happens to a file or in a folder: the kind, and the name inside the folder.
    Source changes(Place &place, const std::string &path, std::uint32_t mask, std::function<void(std::uint32_t, std::string)> then) {
        auto held = std::make_shared<Held<std::uint32_t, std::string>>(place, std::move(then));
        sd_event_source *made = nullptr;
        auto called = [](sd_event_source *, const inotify_event *e, void *to) {
            const char *name = e->name;         // the kernel ends it with a zero; LEN 0: there is none
            Held<std::uint32_t, std::string>::call(to, e->mask, known(e->len ? name : nullptr));
            return 0;
        };
        if (sd_event_add_inotify(event.get(), &made, path.c_str(), mask, called, held.get()) < 0) return {};
        return {made, std::move(held)};
    }
};

// -- D-Bus

// Reads a message from front to back. After the first thing that is not there it only gives empty values, and fine() says so.
class Reader {
    sd_bus_message *m;
    bool good = true;
    bool note(int got) { return good = good && got >= 0; }
public:
    explicit Reader(sd_bus_message *from) : m(from) {}
    [[nodiscard]] bool fine() const { return good; }
    std::string text(char type = 's') {
        const char *out = nullptr;
        return good && note(sd_bus_message_read_basic(m, type, &out)) ? known(out) : std::string();
    }
    bool flag() {
        int out = 0;
        return good && note(sd_bus_message_read_basic(m, 'b', &out)) && out;
    }
    std::uint32_t number() {
        std::uint32_t out = 0;
        if (good) note(sd_bus_message_read_basic(m, 'u', &out));
        return out;
    }
    // Into an array, a struct, a variant: false at the end of what is around it, or where the next thing is something else.
    bool into(char type, const char *contents) {
        int got = good ? sd_bus_message_enter_container(m, type, contents) : 0;
        return note(got) && got > 0;
    }
    void out() { if (good) note(sd_bus_message_exit_container(m)); }
    void skip(const char *types) { if (good) note(sd_bus_message_skip(m, types)); }
    [[nodiscard]] bool more() const { return good && sd_bus_message_at_end(m, 0) == 0; }
    // The type of what a variant holds, "" where there is none.
    std::string holds() {
        char type = 0;
        const char *contents = nullptr;
        return good && sd_bus_message_peek_type(m, &type, &contents) > 0 && type == 'v' ? known(contents) : std::string();
    }
    // EACH(KEY, READER) for every entry of an a{sv}, with the reader before the variant; what it does not read is passed over.
    template <class F> void entries(F each) {
        if (!into('a', "{sv}")) return;
        while (into('e', "sv")) {
            std::string key = text(), type = holds();
            if (!into('v', type.c_str())) break;
            each(key, type, *this);
            while (more()) skip(nullptr);
            out();
            out();
        }
        out();
    }
};

class Message {
    std::unique_ptr<sd_bus_message, With<sd_bus_message_unref>> m;
public:
    Message() = default;
    explicit Message(sd_bus_message *owned) : m(owned) {}
    explicit operator bool() const { return static_cast<bool>(m); }
    sd_bus_message *get() const { return m.get(); }
    Reader read() const { return Reader(m.get()); }
    Message &&text(const std::string &value, char type = 's') && {
        if (m && sd_bus_message_append_basic(m.get(), type, value.c_str()) < 0) m.reset();
        return std::move(*this);
    }
    Message &&number(std::uint32_t value) && {
        if (m && sd_bus_message_append_basic(m.get(), 'u', &value) < 0) m.reset();
        return std::move(*this);
    }
    // An a{sv} with one switch in it.
    Message &&option(const std::string &name, bool value) && {
        int yes = value;
        sd_bus_message *to = m.get();
        if (m && (sd_bus_message_open_container(to, 'a', "{sv}") < 0 || sd_bus_message_open_container(to, 'e', "sv") < 0 || sd_bus_message_append_basic(to, 's', name.c_str()) < 0 ||
                  sd_bus_message_open_container(to, 'v', "b") < 0 || sd_bus_message_append_basic(to, 'b', &yes) < 0 || sd_bus_message_close_container(to) < 0 || sd_bus_message_close_container(to) < 0 || sd_bus_message_close_container(to) < 0)) m.reset();
        return std::move(*this);
    }
};

// What came back: a message, or the name of what went wrong.
struct Reply {
    sd_bus_message *m = nullptr;
    std::string error;
    static Reply from(sd_bus_message *got) {
        const sd_bus_error *wrong = sd_bus_message_get_error(got);
        return {got, wrong ? known(wrong->name) : std::string()};
    }
};

struct Where {
    std::string name, path, interface;
};

class Bus {
    std::unique_ptr<sd_bus, With<sd_bus_flush_close_unref>> bus;
public:
    Bus() = default;
    static Result<Bus> open(bool system) {
        sd_bus *made = nullptr;
        int got = system ? sd_bus_open_system(&made) : sd_bus_open_user(&made);
        if (got < 0) return failed(-got, "cannot reach the", system ? "system bus" : "session bus");
        Bus out;
        out.bus.reset(made);
        return out;
    }
    explicit operator bool() const { return static_cast<bool>(bus); }
    sd_bus *get() const { return bus.get(); }
    Result<> join(const Loop &loop) {
        if (int got = sd_bus_attach_event(bus.get(), loop.get(), SD_EVENT_PRIORITY_NORMAL); got < 0) return failed(-got, "cannot wait for a bus");
        (void)sd_bus_set_exit_on_disconnect(bus.get(), 1);      // the loop ends with 1, and systemd starts us again
        return {};
    }
    std::string id() const {
        sd_id128_t bytes{};
        if (sd_bus_get_bus_id(bus.get(), &bytes) < 0) return {};
        std::string out;
        constexpr std::string_view digits = "0123456789abcdef";
        for (unsigned char b : std::to_array(bytes.bytes)) (out += digits[b >> 4U]) += digits[b & 15U];
        return out;
    }
    // A call to be filled in. START: may it start the program that has the name?
    Message call(const Where &to, const std::string &method, bool start = true) const {
        sd_bus_message *made = nullptr;
        if (sd_bus_message_new_method_call(bus.get(), &made, to.name.c_str(), to.path.c_str(), to.interface.c_str(), method.c_str()) < 0) return Message();
        if (!start) sd_bus_message_set_auto_start(made, 0);
        return Message(made);
    }
    // Sends it and waits. For programs that have nothing else to do.
    Result<Message> ask(const Message &call, ms time) const {
        if (!call) return fail("the call could not be written");
        sd_bus_message *back = nullptr;
        sd_bus_error wrong{};
        int got = sd_bus_call(bus.get(), call.get(), in_us(time), &wrong, &back);
        if (got >= 0) return Message(back);
        Error error{known(wrong.name), -got};
        sd_bus_error_free(&wrong);
        return std::unexpected(std::move(error));
    }
    // Sends it and goes on. THEN gets the answer, or the error, at the latest after TIME.
    Slot ask(Place &place, const Message &call, ms time, std::function<void(const Reply &)> then) const {
        auto held = std::make_shared<Held<const Reply &>>(place, std::move(then));
        sd_bus_slot *made = nullptr;
        auto called = [](sd_bus_message *m, void *to, sd_bus_error *) { Held<const Reply &>::call(to, Reply::from(m)); return 0; };
        if (!call || sd_bus_call_async(bus.get(), &made, call.get(), called, held.get(), in_us(time)) < 0) return {};
        return {made, std::move(held)};
    }
    // Every signal that RULE lets through.
    Slot listen(Place &place, const std::string &rule, std::function<void(sd_bus_message *)> then) const {
        auto held = std::make_shared<Held<sd_bus_message *>>(place, std::move(then));
        sd_bus_slot *made = nullptr;
        auto called = [](sd_bus_message *m, void *to, sd_bus_error *) { Held<sd_bus_message *>::call(to, m); return 0; };
        if (sd_bus_add_match_async(bus.get(), &made, rule.c_str(), called, nullptr, held.get()) < 0) return {};
        return {made, std::move(held)};
    }
    // The process behind a name, 0 when it is gone. The bus itself answers, at once.
    pid_t process(const std::string &name) const {
        sd_bus_creds *found = nullptr;
        if (sd_bus_get_name_creds(bus.get(), name.c_str(), SD_BUS_CREDS_PID, &found) < 0) return 0;
        std::unique_ptr<sd_bus_creds, With<sd_bus_creds_unref>> creds(found);
        pid_t pid = 0;
        return sd_bus_creds_get_pid(found, &pid) < 0 ? 0 : pid;
    }
};

inline const Where the_bus{"org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus"};
inline const Where systemd{"org.freedesktop.systemd1", "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager"};
inline const Where logind{"org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager"};

inline Message get_property(const Bus &bus, const Where &of, const std::string &name) {
    return bus.call({of.name, of.path, "org.freedesktop.DBus.Properties"}, "Get").text(of.interface).text(name);
}

// A descriptor out of an answer, with a life of its own.
inline Fd descriptor(sd_bus_message *m) {
    int lent = -1;
    if (sd_bus_message_read_basic(m, 'h', &lent) < 0 || lent < 0) return Fd();
    return Fd(::fcntl(lent, F_DUPFD_CLOEXEC, 3));
}

inline Message inhibit(const Bus &bus, const std::string &what, const std::string &why, const std::string &mode) {
    return bus.call(logind, "Inhibit").text(what).text("Entropy").text(why).text(mode);
}

}
