// Author: etonedemid
// sd-bus, wrapped: messages are read into values and written from them. What a service says is limited in depth and size.
#include "bus.hpp"
#include <csignal>
#include <deque>
#include <span>

namespace entropy::net {
namespace {

struct Unref {
    void operator()(sd_bus_message *m) const { ::sd_bus_message_unref(m); }
};
using Message = std::unique_ptr<sd_bus_message, Unref>;

constexpr int deepest = 24;
constexpr std::size_t most_values = 200000;

// One value from M. 1: read, 0: the container ends, less: not to be read.
int read_value(sd_bus_message *m, Value &into, std::size_t &count, int depth) {
    char type = 0;
    const char *inside = nullptr;
    int r = ::sd_bus_message_peek_type(m, &type, &inside);
    if (r <= 0) return r;
    if (depth > deepest || ++count > most_values) return -EMSGSIZE;
    const std::string contents = inside ? inside : "";
    auto basic = [&](auto value) {
        const int done = ::sd_bus_message_read_basic(m, type, &value);
        into.type = std::string(1, type);
        if constexpr (std::is_same_v<decltype(value), double>) into.real = value;
        else into.number = static_cast<std::int64_t>(value);
        return done < 0 ? done : 1;
    };
    switch (type) {
    case 'b': case 'i': return basic(int{});
    case 'y': return basic(std::uint8_t{});
    case 'n': return basic(std::int16_t{});
    case 'q': return basic(std::uint16_t{});
    case 'u': return basic(std::uint32_t{});
    case 'x': return basic(std::int64_t{});
    case 't': return basic(std::uint64_t{});
    case 'd': return basic(double{});
    case 's': case 'o': case 'g': {
        const char *text = nullptr;
        r = ::sd_bus_message_read_basic(m, type, &text);
        into.type = std::string(1, type);
        if (r >= 0 && text) into.text = text;
        return r < 0 ? r : 1;
    }
    case 'a':
        if (contents == "y") {
            const void *data = nullptr;
            std::size_t size = 0;
            r = ::sd_bus_message_read_array(m, 'y', &data, &size);
            if (r < 0) return r;
            into.type = "ay";
            if (size) into.text.assign(static_cast<const char *>(data), size);
            return 1;
        }
        into.type = "a" + contents;
        break;
    case 'v': into.type = "v"; break;
    case 'r': into.type = "(" + contents + ")"; break;
    case 'e': into.type = "{" + contents + "}"; break;
    default: return -ENOTSUP;       // no descriptors are expected from anybody
    }
    if ((r = ::sd_bus_message_enter_container(m, type, contents.c_str())) < 0) return r;
    for (;;) {
        Value item;
        r = read_value(m, item, count, depth + 1);
        if (r < 0) return r;
        if (r == 0) break;
        into.items.push_back(std::move(item));
    }
    r = ::sd_bus_message_exit_container(m);
    return r < 0 ? r : 1;
}

std::vector<Value> read_all_values(sd_bus_message *m) {
    std::vector<Value> values;
    std::size_t count = 0;
    for (;;) {
        Value v;
        if (read_value(m, v, count, 0) <= 0) return values;
        values.push_back(std::move(v));
    }
}

int write_value(sd_bus_message *m, const Value &v, int depth = 0) {
    if (v.type.empty() || depth > deepest) return -EINVAL;
    const char type = v.type.front();
    auto basic = [&](auto value) { return ::sd_bus_message_append_basic(m, type, &value); };
    const std::string inside = v.type.substr(1);
    int r = 0;
    switch (type) {
    case 'b': return basic(static_cast<int>(v.number != 0));
    case 'y': return basic(static_cast<std::uint8_t>(v.number));
    case 'n': return basic(static_cast<std::int16_t>(v.number));
    case 'q': return basic(static_cast<std::uint16_t>(v.number));
    case 'i': return basic(static_cast<std::int32_t>(v.number));
    case 'u': return basic(static_cast<std::uint32_t>(v.number));
    case 'x': return basic(static_cast<std::int64_t>(v.number));
    case 't': return basic(static_cast<std::uint64_t>(v.number));
    case 'd': return basic(v.real);
    case 's': case 'o': case 'g': return ::sd_bus_message_append_basic(m, type, v.text.c_str());
    case 'a':
        if (v.type == "ay") return ::sd_bus_message_append_array(m, 'y', v.text.data(), v.text.size());
        r = ::sd_bus_message_open_container(m, 'a', inside.c_str());
        break;
    case 'v':
        if (v.items.size() != 1) return -EINVAL;
        r = ::sd_bus_message_open_container(m, 'v', v.items.front().type.c_str());
        break;
    case '(': r = ::sd_bus_message_open_container(m, 'r', inside.substr(0, inside.size() - 1).c_str()); break;
    case '{': r = ::sd_bus_message_open_container(m, 'e', inside.substr(0, inside.size() - 1).c_str()); break;
    default: return -EINVAL;
    }
    if (r < 0) return r;
    for (const Value &item : v.items)
        if ((r = write_value(m, item, depth + 1)) < 0) return r;
    return ::sd_bus_message_close_container(m);
}

struct BusError {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    BusError() = default;
    BusError(const BusError &) = delete;
    BusError &operator=(const BusError &) = delete;
    ~BusError() { ::sd_bus_error_free(&error); }
};
std::unexpected<Error> told(const sd_bus_error *error, int code, const std::string &member) {
    if (error && error->name) return std::unexpected(Error{std::string(error->name) + " " + (error->message ? error->message : ""), -code});
    return failed(-code, "cannot call", member);
}

Result<Message> request(sd_bus *bus, const std::string &service, const std::string &path, const std::string &interface, const std::string &member,
                        const std::vector<Value> &args) {
    sd_bus_message *raw = nullptr;
    int r = ::sd_bus_message_new_method_call(bus, &raw, service.c_str(), path.c_str(), interface.c_str(), member.c_str());
    if (r < 0) return failed(-r, "cannot call", member);
    Message m(raw);
    // A question must not start a service that somebody has stopped: the panel asks again and again.
    ::sd_bus_message_set_auto_start(raw, 0);
    // As nmcli does: polkit may ask the person in front of the screen.
    ::sd_bus_message_set_allow_interactive_authorization(raw, 1);
    for (const Value &a : args)
        if ((r = write_value(raw, a)) < 0) return failed(-r, "cannot put together the call", member);
    return m;
}

}

struct Bus::Own {
    std::deque<Signal> signals;
    Answer answer;
    std::vector<sd_bus_slot *> slots;
    std::optional<Result<std::vector<Value>>> reply;
    static int on_signal(sd_bus_message *m, void *data, sd_bus_error *) {
        auto *own = static_cast<Own *>(data);
        const char *path = ::sd_bus_message_get_path(m), *interface = ::sd_bus_message_get_interface(m), *member = ::sd_bus_message_get_member(m);
        if (path && interface && member && own->signals.size() < 4096) own->signals.push_back({path, interface, member, read_all_values(m)});
        return 0;
    }
    static int on_reply(sd_bus_message *m, void *data, sd_bus_error *) {
        auto *own = static_cast<Own *>(data);
        if (const sd_bus_error *error = ::sd_bus_message_get_error(m)) own->reply = told(error, -::sd_bus_message_get_errno(m), "it");
        else own->reply = read_all_values(m);
        return 0;
    }
    static int on_call(sd_bus_message *m, void *data, sd_bus_error *) {
        auto *own = static_cast<Own *>(data);
        const char *member = ::sd_bus_message_get_member(m);
        if (!member || !own->answer) return 0;
        if (!own->answer(member, read_all_values(m))) {
            ::sd_bus_reply_method_errorf(m, "org.bluez.Error.Rejected", "Rejected");
            return 1;
        }
        const std::string_view name(member);
        if (name == "RequestPinCode") ::sd_bus_reply_method_return(m, "s", "0000");
        else if (name == "RequestPasskey") ::sd_bus_reply_method_return(m, "u", 0U);
        else ::sd_bus_reply_method_return(m, "");
        return 1;
    }
    Own() = default;
    Own(const Own &) = delete;
    Own &operator=(const Own &) = delete;
    ~Own() { for (sd_bus_slot *s : slots) ::sd_bus_slot_unref(s); }
};

Result<Bus> Bus::system() {
    constexpr std::string_view none = "cannot reach the system bus";
    sd_bus *raw = nullptr;
    if (const int r = ::sd_bus_open_system(&raw); r < 0) return failed(-r, none);
    // sd-bus has no deadline of its own for a bus that takes the call and says nothing. Until it has greeted us it is closed without a
    // flush, which would wait for it as well.
    std::unique_ptr<sd_bus, decltype(&::sd_bus_close_unref)> stranger(raw, &::sd_bus_close_unref);
    const auto until = std::chrono::steady_clock::now() + Ms(5000);
    for (;;) {
        int r = ::sd_bus_is_ready(raw);
        if (r > 0) break;
        if (r == 0) r = ::sd_bus_process(raw, nullptr);
        if (r < 0) return failed(-r, none);
        if (r > 0) continue;
        const auto left = std::chrono::duration_cast<std::chrono::microseconds>(until - std::chrono::steady_clock::now()).count();
        if (left <= 0) return failed(ETIMEDOUT, none);
        ::sd_bus_wait(raw, static_cast<std::uint64_t>(left));
    }
    Bus b;
    b.bus.reset(stranger.release());
    b.own = std::make_shared<Own>();
    return b;
}

Result<std::vector<Value>> Bus::call(const std::string &service, const std::string &path, const std::string &interface, const std::string &member,
                                     const std::vector<Value> &args, Ms time) {
    auto m = request(bus.get(), service, path, interface, member, args);
    if (!m) return std::unexpected(std::move(m.error()));
    BusError error;
    sd_bus_message *raw = nullptr;
    const int r = ::sd_bus_call(bus.get(), m->get(), static_cast<std::uint64_t>(time.count()) * 1000, &error.error, &raw);
    const Message reply(raw);
    if (r < 0) return told(&error.error, r, member);
    return read_all_values(reply.get());
}
Result<Value> Bus::get(const std::string &service, const std::string &path, const std::string &interface, const std::string &name, Ms time) {
    auto answer = call(service, path, "org.freedesktop.DBus.Properties", "Get", {Value::string(interface), Value::string(name)}, time);
    if (!answer) return std::unexpected(std::move(answer.error()));
    if (answer->empty()) return fail("an empty answer");
    return answer->front().in();
}
Result<Value> Bus::all(const std::string &service, const std::string &path, const std::string &interface, Ms time) {
    auto answer = call(service, path, "org.freedesktop.DBus.Properties", "GetAll", {Value::string(interface)}, time);
    if (!answer) return std::unexpected(std::move(answer.error()));
    if (answer->empty()) return fail("an empty answer");
    return std::move(answer->front());
}
Result<> Bus::set(const std::string &service, const std::string &path, const std::string &interface, const std::string &name, Value value) {
    auto answer = call(service, path, "org.freedesktop.DBus.Properties", "Set", {Value::string(interface), Value::string(name), Value::variant(std::move(value))});
    if (!answer) return std::unexpected(std::move(answer.error()));
    return {};
}

Result<> Bus::watch(const std::string &rule) {
    sd_bus_slot *slot = nullptr;
    if (const int r = ::sd_bus_add_match(bus.get(), &slot, rule.c_str(), Own::on_signal, own.get()); r < 0) return failed(-r, "cannot listen on the bus");
    own->slots.push_back(slot);
    return {};
}
std::optional<Signal> Bus::next(Ms time) {
    const auto until = std::chrono::steady_clock::now() + time;
    while (own->signals.empty()) {
        const int r = ::sd_bus_process(bus.get(), nullptr);
        if (r < 0) return std::nullopt;
        if (r > 0) continue;
        const auto left = std::chrono::duration_cast<std::chrono::microseconds>(until - std::chrono::steady_clock::now()).count();
        if (left <= 0 || ::sd_bus_wait(bus.get(), static_cast<std::uint64_t>(left)) < 0) return std::nullopt;     // a signal of the system ends the wait too
    }
    Signal first = std::move(own->signals.front());
    own->signals.pop_front();
    return first;
}

Result<> Bus::serve(const std::string &ours, Answer answer) {
    sd_bus_slot *slot = nullptr;
    own->answer = std::move(answer);
    if (const int r = ::sd_bus_add_object(bus.get(), &slot, ours.c_str(), Own::on_call, own.get()); r < 0) return failed(-r, "cannot answer on the bus");
    own->slots.push_back(slot);
    return {};
}
Result<std::vector<Value>> Bus::call_serving(const std::string &service, const std::string &path, const std::string &interface, const std::string &member,
                                             Ms time, const std::function<bool()> &stop) {
    auto m = request(bus.get(), service, path, interface, member, {});
    if (!m) return std::unexpected(std::move(m.error()));
    own->reply.reset();
    sd_bus_slot *slot = nullptr;
    const auto usec = static_cast<std::uint64_t>(time.count()) * 1000;
    if (const int r = ::sd_bus_call_async(bus.get(), &slot, m->get(), Own::on_reply, own.get(), usec); r < 0) return failed(-r, "cannot call", member);
    const std::unique_ptr<sd_bus_slot, decltype(&::sd_bus_slot_unref)> pending(slot, &::sd_bus_slot_unref);
    const auto until = std::chrono::steady_clock::now() + time;
    while (!own->reply) {
        if (stop && stop()) return fail("cancelled");
        const int r = ::sd_bus_process(bus.get(), nullptr);
        if (r < 0) return failed(-r, "lost the bus during", member);
        if (r > 0) continue;
        if (std::chrono::steady_clock::now() >= until) return std::unexpected(Error{"org.freedesktop.DBus.Error.Timeout timed out", ETIMEDOUT});
        ::sd_bus_wait(bus.get(), 100000);
    }
    return std::move(*own->reply);
}

}
