// Author: etonedemid
#include "bus.hpp"
#include "places.hpp"
#include <cstddef>
#include <entropy/socket.hpp>
#include <sys/uio.h>

using namespace entropy;

namespace start {
namespace {

constexpr std::size_t longest = 1U << 20U;      // an answer here is a number, a sentence or a short list
constexpr std::size_t most_kept = 256;

std::string packed(std::uint32_t number, const Call &call) {
    Packer out;
    out.byte('l'), out.byte(Message::wish), out.byte(0), out.byte(1);       // little end first, a call that wants an answer, version 1
    out.number(static_cast<std::uint32_t>(call.body.size())), out.number(number);
    std::size_t size_at = out.size();
    out.number(0);
    std::size_t begin = out.size();
    auto field = [&](unsigned code, std::string_view kind, std::string_view value) {
        out.align(8);
        out.byte(code), out.signature(kind);
        if (kind == "g") out.signature(value);
        else out.text(value);
    };
    field(1, "o", call.path), field(2, "s", call.interface), field(3, "s", call.member), field(6, "s", call.to);
    if (!call.signature.empty()) field(8, "g", call.signature);
    out.put_size(size_at, out.size() - begin);
    out.align(8);
    return out.all() + call.body;
}

// The kernel's envelope around one file: cmsghdr with what comes behind it.
struct Envelope {
    decltype(cmsghdr::cmsg_len) size;
    int level, type, file;
};
static_assert(offsetof(Envelope, level) == offsetof(cmsghdr, cmsg_level) && offsetof(Envelope, type) == offsetof(cmsghdr, cmsg_type) && offsetof(Envelope, file) == CMSG_LEN(0)
    && sizeof(Envelope) == CMSG_SPACE(sizeof(int)));

// recvmsg(): some bytes, and FILE when one came along. There is room for one; the kernel closes what does not fit.
ssize_t receive(const Fd &from, std::span<char> room, Fd &file) {
    Envelope beside{};
    iovec into{room.data(), room.size()};
    msghdr message{};
    message.msg_iov = &into, message.msg_iovlen = 1, message.msg_control = &beside, message.msg_controllen = sizeof beside;
    ssize_t n = ::recvmsg(from.get(), &message, MSG_CMSG_CLOEXEC);
    if (n >= 0 && message.msg_controllen >= CMSG_LEN(sizeof(int)) && beside.level == SOL_SOCKET && beside.type == SCM_RIGHTS && beside.size >= CMSG_LEN(sizeof(int)))
        file = Fd(beside.file);
    return n;
}

}

std::optional<std::size_t> message_size(std::string_view head) {
    Unpacker in(head);
    auto end = in.byte();
    if (!end || *end != 'l') return std::nullopt;
    for (int i = 0; i < 3; ++i) (void)in.byte();
    auto body = in.number(), number = in.number(), fields = in.number();
    if (!body || !number || !fields || *body > longest || *fields > longest) return std::nullopt;
    return message_head + (std::size_t{*fields} + 7) / 8 * 8 + *body;
}

std::optional<Message> message_of(std::string_view whole) {
    auto size = message_size(whole.substr(0, message_head));
    if (!size || whole.size() != *size) return std::nullopt;
    Message out;
    Unpacker in(whole);
    (void)in.byte();
    out.type = in.byte().value_or(0);
    (void)in.byte(), (void)in.byte();
    std::size_t body = in.number().value_or(0);
    (void)in.number();
    std::size_t fields = in.number().value_or(0);
    // The fields alone, on the same places as in the whole: 16 is a multiple of 8.
    Unpacker field(whole.substr(message_head, fields));
    while (field.more()) {
        if (!field.align(8)) return std::nullopt;
        if (!field.more()) break;
        auto code = field.byte();
        auto kind = field.signature();
        if (!code || !kind) return std::nullopt;
        if (*kind == "u") {
            auto value = field.number();
            if (!value) return std::nullopt;
            if (*code == 5) out.answers = *value;
            if (*code == 9) out.files = *value;
        } else if (*kind == "s" || *kind == "o" || *kind == "g") {
            auto value = *kind == "g" ? field.signature() : field.text();
            if (!value) return std::nullopt;
            if (*code == 1) out.path = *value;
            if (*code == 2) out.interface = *value;
            if (*code == 3) out.member = *value;
            if (*code == 4) out.wrong = *value;
            if (*code == 8) out.signature = *value;
        } else return std::nullopt;
    }
    out.body = whole.substr(whole.size() - body);
    return out;
}

std::string Bus::socket_of(std::string_view address) {
    // The first of several, as libsystemd tries them; a way that is no plain path is not ours.
    std::string_view first = address.substr(0, address.find(';'));
    constexpr std::string_view kind = "unix:";
    if (!first.starts_with(kind)) return {};
    first.remove_prefix(kind.size());
    while (!first.empty()) {
        std::string_view part = first.substr(0, first.find(','));
        first.remove_prefix(std::min(first.size(), part.size() + 1));
        if (!part.starts_with("path=")) continue;
        part.remove_prefix(5);
        std::string out;
        while (!part.empty()) {
            if (part.front() == '%') {
                int high = part.size() < 3 ? -1 : hex_digit(part[1]), low = part.size() < 3 ? -1 : hex_digit(part[2]);
                if (high < 0 || low < 0 || high + low == 0) return {};
                out += static_cast<char>(high * 16 + low);
                part.remove_prefix(3);
            } else out += part.front(), part.remove_prefix(1);
        }
        return out;
    }
    return {};
}
std::string Bus::of_user() {
    std::string address = environment("DBUS_SESSION_BUS_ADDRESS");
    return address.empty() ? session_folder() + "/bus" : socket_of(address);
}
std::string Bus::of_system() {
    std::string address = environment("DBUS_SYSTEM_BUS_ADDRESS");
    return address.empty() ? "/run/dbus/system_bus_socket" : socket_of(address);
}

// Reads until SIZE bytes are there. The first rounds hold lines of words, then messages: what came too early waits in REST.
Result<> Bus::fill(std::size_t size, const Deadline &deadline) {
    std::array<char, 4096> buffer;
    while (rest.size() < size) {
        ssize_t n = receive(fd, buffer, came);
        if (n > 0) { rest.append(buffer.data(), static_cast<std::size_t>(n)); continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) return fail("the bus hung up");
        if (errno != EAGAIN) return failed(errno, "cannot hear the bus");
        if (!ready(fd, POLLIN, deadline)) return fail("no answer in time");
    }
    return {};
}

Result<Bus> Bus::open(const std::string &socket, const Deadline &deadline) {
    auto line = connect_unix(socket, deadline);
    if (!line) return std::unexpected(std::move(line.error()));
    Bus bus(std::move(*line));
    // We say WORDS and hear one line, and nothing follows it before our next words.
    auto agreed = [&](std::string_view words, std::string_view answer) -> Result<> {
        if (auto said = say(bus.fd, words, deadline); !said) return said;
        bus.rest.clear();
        while (!bus.rest.ends_with("\r\n")) {
            if (bus.rest.size() > 512) return fail("the bus does not speak as a bus");
            if (auto more = bus.fill(bus.rest.size() + 1, deadline); !more) return more;
        }
        if (!bus.rest.starts_with(answer)) return fail("the bus does not let us in");
        return {};
    };
    // Who we are, in the digits of our number, each written as two hex digits. The kernel vouches for it.
    std::string hello(1, '\0');
    hello += "AUTH EXTERNAL ";
    for (char digit : std::to_string(::getuid())) (hello += '3') += digit;
    if (auto in = agreed(hello += "\r\n", "OK "); !in) return std::unexpected(std::move(in.error()));
    if (auto files = agreed("NEGOTIATE_UNIX_FD\r\n", ""); !files) return std::unexpected(std::move(files.error()));     // a bus without files says ERROR, and we go on
    bus.rest.clear();
    std::string first = "BEGIN\r\n" + packed(1, {.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "Hello"});
    if (auto said = say(bus.fd, first, deadline); !said) return std::unexpected(std::move(said.error()));
    return bus;
}

Result<Message> Bus::message(const Deadline &deadline) {
    // A bus that talks without a pause never makes us wait, so the clock is looked at here.
    if (deadline.over() && !ready(fd, POLLIN, deadline)) return fail("no answer in time");
    if (auto more = fill(message_head, deadline); !more) return std::unexpected(std::move(more.error()));
    auto size = message_size(std::string_view(rest).substr(0, message_head));
    if (!size) return fail("the bus sent something that is no message");
    if (auto more = fill(*size, deadline); !more) return std::unexpected(std::move(more.error()));
    auto out = message_of(std::string_view(rest).substr(0, *size));
    if (!out) return fail("the bus sent something that is no message");
    rest.erase(0, *size);
    if (out->files) out->file = std::move(came);
    return std::move(*out);
}

Result<Message> Bus::call(const Call &wish, const Deadline &deadline) {
    const std::uint32_t number = ++last;
    if (auto said = say(fd, packed(number, wish), deadline); !said) return std::unexpected(std::move(said.error()));
    while (!deadline.over()) {
        auto got = message(deadline);
        if (!got) return got;
        if (got->type == Message::signal && kept.size() < most_kept) kept.push_back(std::move(*got));
        else if (got->type == Message::error && (got->answers == number || got->answers == 1)) {
            Unpacker in(got->body);
            auto why = got->signature.starts_with('s') ? in.text() : std::nullopt;
            return fail(wish.member + ": " + (why ? std::string(*why) : got->wrong));
        } else if (got->type == Message::answer && got->answers == number) return got;
    }
    return fail("no answer in time");
}

Result<Message> Bus::next(const Deadline &deadline) {
    if (!kept.empty()) {
        Message first = std::move(kept.front());
        kept.pop_front();
        return first;
    }
    for (;;) {
        auto got = message(deadline);
        if (!got || got->type == Message::signal) return got;
        if (deadline.over()) return fail("no answer in time");
    }
}

Result<> Bus::hear(const std::string &rule, const Deadline &deadline) {
    Packer body;
    body.text(rule);
    auto said = call({.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "AddMatch", .signature = "s", .body = body.all()}, deadline);
    if (!said) return std::unexpected(std::move(said.error()));
    return {};
}

bool notices_ready() {
    const Deadline soon(std::chrono::seconds(1));
    auto bus = Bus::open(Bus::of_user(), soon);
    if (!bus) return false;
    Packer body;
    body.text("org.freedesktop.Notifications");
    auto said = bus->call({.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "NameHasOwner", .signature = "s", .body = body.all()}, soon);
    return said && Unpacker(said->body).number() == 1U;
}

Result<std::string> property(Bus &bus, const std::string &to, const std::string &path, const std::string &interface, const std::string &name, const Deadline &deadline) {
    Packer body;
    body.text(interface), body.text(name);
    auto said = bus.call({.to = to, .path = path, .interface = "org.freedesktop.DBus.Properties", .member = "Get", .signature = "ss", .body = body.all()}, deadline);
    if (!said) return std::unexpected(std::move(said.error()));
    Unpacker in(said->body);
    auto kind = in.signature();
    if (kind == "s")
        if (auto text = in.text()) return std::string(*text);
    if (kind == "b")
        if (auto yes = in.number()) return std::string(*yes ? "true" : "false");
    if (kind == "t" && in.align(8))
        if (auto low = in.number(), high = in.number(); low && high) return std::to_string(std::uint64_t{*high} << 32U | *low);
    return fail(name + " is not what it was");
}

}
