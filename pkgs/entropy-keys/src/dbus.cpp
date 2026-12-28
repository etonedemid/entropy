// Author: etonedemid
#include "dbus.hpp"
#include <entropy/socket.hpp>
#include <entropy/text.hpp>

using namespace entropy;

namespace keys {
namespace {

constexpr std::size_t longest = 1U << 20U;      // an answer here is a number or a sentence

std::string message(std::uint32_t number, const Call &call) {
    Packer out;
    out.byte('l'), out.byte(1), out.byte(0), out.byte(1);      // little end first, a call that wants an answer, version 1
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

// Reads until SIZE bytes are there. The first rounds hold a line of words, then messages: what came too early waits in REST.
Result<> fill(const Fd &fd, std::string &rest, std::size_t size, const Deadline &deadline) {
    std::array<char, 4096> buffer;
    while (rest.size() < size) {
        ssize_t n = ::recv(fd.get(), buffer.data(), buffer.size(), 0);
        if (n > 0) { rest.append(buffer.data(), static_cast<std::size_t>(n)); continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) return fail("the bus hung up");
        if (errno != EAGAIN) return failed(errno, "cannot hear the bus");
        if (!ready(fd, POLLIN, deadline)) return fail("no answer in time");
    }
    return {};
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
        } else if (*kind == "s" || *kind == "o" || *kind == "g") {
            auto value = *kind == "g" ? field.signature() : field.text();
            if (!value) return std::nullopt;
            if (*code == 4) out.error = *value;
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

Result<Bus> Bus::open(const std::string &socket, const Deadline &deadline) {
    auto fd = connect_unix(socket, deadline);
    if (!fd) return std::unexpected(std::move(fd.error()));
    // Who we are, in the digits of our number, each written as two hex digits. The kernel vouches for it.
    std::string hello(1, '\0');
    hello += "AUTH EXTERNAL ";
    for (char digit : std::to_string(::getuid())) (hello += '3') += digit;
    if (auto said = say(*fd, hello += "\r\n", deadline); !said) return std::unexpected(std::move(said.error()));
    std::string line;
    while (!line.ends_with("\r\n")) {
        if (line.size() > 512) return fail("the bus does not speak as a bus");
        // Nothing follows this line before our next word.
        if (auto more = fill(*fd, line, line.size() + 1, deadline); !more) return std::unexpected(std::move(more.error()));
    }
    if (!line.starts_with("OK ")) return fail("the bus does not let us in");
    if (auto said = say(*fd, "BEGIN\r\n", deadline); !said) return std::unexpected(std::move(said.error()));
    return Bus(std::move(*fd));
}

Result<Message> Bus::call(const Call &wish, const Deadline &deadline) {
    // Both in one go: the bus takes them in order, and the first gives us the name that the second needs.
    const std::string both = message(1, {.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "Hello", .signature = {}, .body = {}}) + message(2, wish);
    if (auto said = say(fd, both, deadline); !said) return std::unexpected(std::move(said.error()));
    std::string rest;
    for (;;) {
        // A bus that talks without a pause never makes us wait, so the clock is looked at here.
        if (deadline.over()) return fail("no answer in time");
        if (auto more = fill(fd, rest, message_head, deadline); !more) return std::unexpected(std::move(more.error()));
        auto size = message_size(std::string_view(rest).substr(0, message_head));
        if (!size) return fail("the bus sent something that is no message");
        if (auto more = fill(fd, rest, *size, deadline); !more) return std::unexpected(std::move(more.error()));
        auto message = message_of(std::string_view(rest).substr(0, *size));
        if (!message) return fail("the bus sent something that is no message");
        rest.erase(0, *size);
        if ((message->type == 2 || message->type == 3) && (message->answers == 2 || (message->answers == 1 && message->type == 3))) return std::move(*message);
    }
}

}
