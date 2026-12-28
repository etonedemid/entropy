// Author: etonedemid
// A message bus, for one call and its answer: what `busctl call` and brightnessctl do through libsystemd. The layout is the one of
// the D-Bus specification: every number on a multiple of its size, a text with its length before it and a zero behind it.
#pragma once
#include <chrono>
#include <cstdint>
#include <entropy/error.hpp>
#include <entropy/owned.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace keys {

class Packer {
    std::string bytes;
public:
    void align(std::size_t to) { bytes.resize((bytes.size() + to - 1) / to * to); }
    void byte(unsigned value) { bytes += static_cast<char>(static_cast<unsigned char>(value)); }
    void number(std::uint32_t value) {
        align(4);
        for (unsigned i = 0; i < 4; ++i) byte(value >> (8 * i) & 0xffU);
    }
    void text(std::string_view value) { number(static_cast<std::uint32_t>(value.size())), (bytes += value) += '\0'; }
    void signature(std::string_view value) { byte(static_cast<unsigned>(value.size())), (bytes += value) += '\0'; }
    [[nodiscard]] std::size_t size() const { return bytes.size(); }
    [[nodiscard]] const std::string &all() const { return bytes; }
    // Four bytes further up say how much came since.
    void put_size(std::size_t at, std::size_t size) {
        for (unsigned i = 0; i < 4; ++i) bytes.at(at + i) = static_cast<char>(static_cast<unsigned char>(size >> (8 * i) & 0xffU));
    }
};

// Reads what somebody sent. Every step says whether it was there.
class Unpacker {
    std::string_view bytes;
    std::size_t at = 0;
public:
    explicit Unpacker(std::string_view from) : bytes(from) {}
    bool align(std::size_t to) { return (at = (at + to - 1) / to * to) <= bytes.size(); }
    std::optional<unsigned char> byte() { return at < bytes.size() ? std::optional(static_cast<unsigned char>(bytes[at++])) : std::nullopt; }
    std::optional<std::uint32_t> number() {
        if (!align(4) || bytes.size() - at < 4) return std::nullopt;
        std::uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= std::uint32_t{static_cast<unsigned char>(bytes[at++])} << (8 * i);
        return value;
    }
    std::optional<std::string_view> text() { auto size = number(); return size ? piece(*size) : std::nullopt; }
    std::optional<std::string_view> signature() { auto size = byte(); return size ? piece(*size) : std::nullopt; }
    [[nodiscard]] bool more() const { return at < bytes.size(); }
private:
    std::optional<std::string_view> piece(std::size_t size) {
        if (bytes.size() - at < size + 1 || bytes[at + size] != '\0') return std::nullopt;
        auto out = bytes.substr(at, size);
        at += size + 1;
        return out;
    }
};

struct Message {
    unsigned char type = 0;             // 2: the answer, 3: an error
    std::uint32_t answers = 0;          // the number of the call it is for
    std::string error, signature, body;
};
// How long the message is that begins with these 16 bytes; nothing when it is none of ours or longer than it may be.
inline constexpr std::size_t message_head = 16;
std::optional<std::size_t> message_size(std::string_view head);
std::optional<Message> message_of(std::string_view whole);

struct Call {
    std::string to, path, interface, member, signature, body;
};

class Bus {
    entropy::Fd fd;
    explicit Bus(entropy::Fd from) : fd(std::move(from)) {}
public:
    // The socket that ADDRESS names ("unix:path=/run/user/1000/bus,guid=..."), or "" for what only a library knows.
    static std::string socket_of(std::string_view address);
    static entropy::Result<Bus> open(const std::string &socket, const entropy::Deadline &deadline);
    // What came back, an error of the other side's included. Once.
    entropy::Result<Message> call(const Call &call, const entropy::Deadline &deadline);
};

}
