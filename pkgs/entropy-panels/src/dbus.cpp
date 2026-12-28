// Author: etonedemid
#include "dbus.hpp"
#include <bit>
#include <entropy/socket.hpp>
#include <entropy/text.hpp>
#include <format>

using namespace entropy;

namespace panels {
namespace {

constexpr std::size_t longest = 1U << 20U;

// Reads values by their signature. Every step says whether it was there; depth and number of values have a limit.
struct Reader {
    std::string_view bytes;
    std::size_t at = 0, values = 0;

    bool align(std::size_t to) { return (at = (at + to - 1) / to * to) <= bytes.size(); }
    std::optional<std::uint64_t> fixed(std::size_t size) {
        if (!align(size) || bytes.size() - at < size) return std::nullopt;
        std::uint64_t value = 0;
        for (std::size_t i = 0; i < size; ++i) value |= std::uint64_t{static_cast<unsigned char>(bytes[at++])} << (8 * i);
        return value;
    }
    std::optional<std::string_view> piece(std::optional<std::uint64_t> size) {
        if (!size || *size > bytes.size() || bytes.size() - at < *size + 1 || bytes[at + static_cast<std::size_t>(*size)] != '\0') return std::nullopt;
        const auto out = bytes.substr(at, static_cast<std::size_t>(*size));
        at += out.size() + 1;
        return out;
    }
    static std::size_t alignment(char kind) {
        switch (kind) {
        case 'n': case 'q': return 2;
        case 'b': case 'i': case 'u': case 'h': case 's': case 'o': case 'a': return 4;
        case 'x': case 't': case 'd': case '(': case '{': return 8;
        default: return 1;
        }
    }
    // How much of SIGNATURE is one complete type.
    static std::size_t type_length(std::string_view signature, int depth = 0) {
        if (signature.empty() || depth > 32) return 0;
        const char c = signature.front();
        if (c == 'a') { const std::size_t n = type_length(signature.substr(1), depth + 1); return n ? n + 1 : 0; }
        if (c == '(' || c == '{') {
            std::size_t i = 1;
            while (i < signature.size() && signature[i] != ')' && signature[i] != '}') {
                const std::size_t n = type_length(signature.substr(i), depth + 1);
                if (!n) return 0;
                i += n;
            }
            return i < signature.size() && i > 1 ? i + 1 : 0;
        }
        return std::string_view("ybnqiuxtdhsogv").contains(c) ? 1 : 0;
    }
    static Json number_of(std::string text) {
        Json out;
        out.type = Json::Number;
        out.text = std::move(text);
        return out;
    }
    // One value of the complete type at the front of SIGNATURE.
    std::optional<Json> value(std::string_view signature, int depth) {
        if (signature.empty() || depth > 32 || ++values > 20000) return std::nullopt;
        const char kind = signature.front();
        if (kind == 'y' || kind == 'n' || kind == 'q' || kind == 'i' || kind == 'u' || kind == 'h' || kind == 'x' || kind == 't' || kind == 'b' || kind == 'd') {
            const auto raw = fixed(kind == 'y' ? 1 : kind == 'n' || kind == 'q' ? 2 : kind == 'x' || kind == 't' || kind == 'd' ? 8 : 4);
            if (!raw) return std::nullopt;
            if (kind == 'b') return Json(*raw != 0);
            if (kind == 'd') return number_of(std::format("{}", std::bit_cast<double>(*raw)));
            if (kind == 'n') return number_of(std::to_string(static_cast<std::int16_t>(*raw)));
            if (kind == 'i') return number_of(std::to_string(static_cast<std::int32_t>(*raw)));
            if (kind == 'x') return number_of(std::to_string(static_cast<std::int64_t>(*raw)));
            return number_of(std::to_string(*raw));
        }
        if (kind == 's' || kind == 'o' || kind == 'g') {
            const auto text = piece(fixed(kind == 'g' ? 1 : 4));
            return text ? std::optional(Json(std::string(*text))) : std::nullopt;
        }
        if (kind == 'v') {
            const auto inner = piece(fixed(1));
            if (!inner || type_length(*inner) != inner->size()) return std::nullopt;
            return value(*inner, depth + 1);
        }
        if (kind == 'a') {
            const std::string_view element = signature.substr(1, type_length(signature.substr(1)));
            const auto size = fixed(4);
            if (element.empty() || !size || *size > longest || !align(alignment(element.front())) || bytes.size() - at < *size) return std::nullopt;
            const std::size_t end = at + static_cast<std::size_t>(*size);
            const bool dictionary = element.front() == '{';
            Json out = dictionary ? Json::object() : Json::array();
            while (at < end) {
                if (dictionary) {
                    if (!align(8)) return std::nullopt;
                    auto key = value(element.substr(1), depth + 1);
                    if (!key) return std::nullopt;
                    auto item = value(element.substr(1 + type_length(element.substr(1))), depth + 1);
                    if (!item) return std::nullopt;
                    out.keys.push_back(key->str());
                    out.items.push_back(std::move(*item));
                } else {
                    auto item = value(element, depth + 1);
                    if (!item) return std::nullopt;
                    out.items.push_back(std::move(*item));
                }
            }
            return at == end ? std::optional(std::move(out)) : std::nullopt;
        }
        if (kind == '(') {
            if (!align(8)) return std::nullopt;
            Json out = Json::array();
            for (std::string_view inner = signature.substr(1); !inner.empty() && inner.front() != ')'; inner.remove_prefix(type_length(inner))) {
                auto item = type_length(inner) ? value(inner, depth + 1) : std::nullopt;
                if (!item) return std::nullopt;
                out.items.push_back(std::move(*item));
            }
            return out;
        }
        return std::nullopt;
    }
};

struct Wish {
    std::string_view to, path, interface, member, signature;
    std::string body;
};
std::string message(std::uint32_t number, const Wish &call) {
    Packer out;
    out.byte('l'), out.byte(1), out.byte(0), out.byte(1);
    out.number(static_cast<std::uint32_t>(call.body.size())), out.number(number);
    const std::size_t size_at = out.size();
    out.number(0);
    const std::size_t begin = out.size();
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

Result<> fill(const Fd &fd, std::string &rest, std::size_t size, const Deadline &deadline) {
    std::array<char, 4096> buffer;
    while (rest.size() < size) {
        const ssize_t n = ::recv(fd.get(), buffer.data(), buffer.size(), 0);
        if (n > 0) { rest.append(buffer.data(), static_cast<std::size_t>(n)); continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) return fail("the bus hung up");
        if (errno != EAGAIN) return failed(errno, "cannot hear the bus");
        if (!ready(fd, POLLIN, deadline)) return fail("no answer in time");
    }
    return {};
}

std::string socket_of(std::string_view address) {
    std::string_view first = address.substr(0, address.find(';'));
    if (!first.starts_with("unix:")) return {};
    first.remove_prefix(5);
    while (!first.empty()) {
        std::string_view part = first.substr(0, first.find(','));
        first.remove_prefix(std::min(first.size(), part.size() + 1));
        if (part.starts_with("path=") && !part.contains('%')) return std::string(part.substr(5));
    }
    return {};
}

}

std::optional<std::size_t> message_size(std::string_view head) {
    Reader in{head};
    const auto end = in.fixed(1);
    if (!end || *end != 'l') return std::nullopt;
    (void)in.fixed(1), (void)in.fixed(1), (void)in.fixed(1);
    const auto body = in.fixed(4), number = in.fixed(4), fields = in.fixed(4);
    if (!body || !number || !fields || *body > longest || *fields > longest) return std::nullopt;
    return message_head + static_cast<std::size_t>((*fields + 7) / 8 * 8 + *body);
}

std::optional<Message> message_of(std::string_view whole) {
    const auto size = message_size(whole.substr(0, message_head));
    if (!size || whole.size() != *size) return std::nullopt;
    Message out;
    Reader in{whole};
    (void)in.fixed(1);
    out.type = static_cast<unsigned char>(in.fixed(1).value_or(0));
    (void)in.fixed(1), (void)in.fixed(1);
    const std::size_t body = static_cast<std::size_t>(in.fixed(4).value_or(0));
    (void)in.fixed(4);
    const std::size_t length = static_cast<std::size_t>(in.fixed(4).value_or(0));
    Reader field{whole.substr(message_head, length)};
    while (field.at < field.bytes.size()) {
        if (!field.align(8)) return std::nullopt;
        if (field.at >= field.bytes.size()) break;
        const auto code = field.fixed(1);
        const auto kind = field.piece(field.fixed(1));
        if (!code || !kind) return std::nullopt;
        if (*kind == "u") {
            const auto value = field.fixed(4);
            if (!value) return std::nullopt;
            if (*code == 5) out.answers = static_cast<std::uint32_t>(*value);
        } else if (*kind == "s" || *kind == "o" || *kind == "g") {
            const auto value = field.piece(field.fixed(*kind == "g" ? 1 : 4));
            if (!value) return std::nullopt;
            if (*code == 4) out.error = *value;
            if (*code == 8) out.signature = *value;
        } else return std::nullopt;
    }
    out.body = whole.substr(whole.size() - body);
    return out;
}

std::optional<Json> values_of(std::string_view signature, std::string_view body) {
    Reader in{body};
    Json out = Json::array();
    while (!signature.empty()) {
        const std::size_t n = Reader::type_length(signature);
        auto value = n ? in.value(signature.substr(0, n), 0) : std::nullopt;
        if (!value) return std::nullopt;
        out.items.push_back(std::move(*value));
        signature.remove_prefix(n);
    }
    return out;
}

Result<Bus> Bus::system(const Deadline &deadline) {
    const std::string address = environment("DBUS_SYSTEM_BUS_ADDRESS");
    auto fd = connect_unix(address.empty() ? "/run/dbus/system_bus_socket" : socket_of(address), deadline);
    if (!fd) return std::unexpected(std::move(fd.error()));
    std::string hello(1, '\0');
    hello += "AUTH EXTERNAL ";
    for (char digit : std::to_string(::getuid())) (hello += '3') += digit;
    if (auto said = say(*fd, hello += "\r\n", deadline); !said) return std::unexpected(std::move(said.error()));
    std::string line;
    while (!line.ends_with("\r\n")) {
        if (line.size() > 512) return fail("the bus does not speak as a bus");
        if (auto more = fill(*fd, line, line.size() + 1, deadline); !more) return std::unexpected(std::move(more.error()));
    }
    if (!line.starts_with("OK ")) return fail("the bus does not let us in");
    Bus bus(std::move(*fd));
    const std::string first = "BEGIN\r\n" + message(1, {.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "Hello", .signature = {}, .body = {}});
    if (auto said = say(bus.fd, first, deadline); !said) return std::unexpected(std::move(said.error()));
    bus.sent = 1;
    return bus;
}

Result<Message> Bus::answer(std::uint32_t to, const Deadline &deadline) {
    for (;;) {
        // A bus that talks without a pause never makes us wait, so the clock is looked at here.
        if (deadline.over()) return fail("no answer in time");
        if (auto more = fill(fd, rest, message_head, deadline); !more) return std::unexpected(std::move(more.error()));
        const auto size = message_size(std::string_view(rest).substr(0, message_head));
        if (!size) return fail("the bus sent something that is no message");
        if (auto more = fill(fd, rest, *size, deadline); !more) return std::unexpected(std::move(more.error()));
        auto got = message_of(std::string_view(rest).substr(0, *size));
        if (!got) return fail("the bus sent something that is no message");
        rest.erase(0, *size);
        if ((got->type == 2 || got->type == 3) && got->answers == to) return std::move(*got);
    }
}

Result<Json> Bus::call(std::string_view to, std::string_view path, std::string_view interface, std::string_view member, std::string_view signature,
                       const std::string &body, const Deadline &deadline) {
    const std::uint32_t number = ++sent;
    if (auto said = say(fd, message(number, {to, path, interface, member, signature, body}), deadline); !said) return std::unexpected(std::move(said.error()));
    auto got = answer(number, deadline);
    if (!got) return std::unexpected(std::move(got.error()));
    auto values = values_of(got->signature, got->body);
    if (got->type == 3) return fail(values && !values->items.empty() && values->items.front().is_string() ? values->items.front().text : got->error);
    if (!values) return fail("the answer of " + std::string(to) + " cannot be read");
    return std::move(*values);
}

Result<Json> Bus::property(std::string_view to, std::string_view path, std::string_view interface, std::string_view name, const Deadline &deadline) {
    Packer body;
    body.text(interface), body.text(name);
    auto got = call(to, path, "org.freedesktop.DBus.Properties", "Get", "ss", body.all(), deadline);
    if (!got) return got;
    return got->items.empty() ? Json() : std::move(got->items.front());
}

Result<Json> Bus::properties(std::string_view to, std::string_view path, std::string_view interface, const Deadline &deadline) {
    Packer body;
    body.text(interface);
    auto got = call(to, path, "org.freedesktop.DBus.Properties", "GetAll", "s", body.all(), deadline);
    if (!got) return got;
    return got->items.empty() ? Json::object() : std::move(got->items.front());
}

}
