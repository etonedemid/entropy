// Author: etonedemid
// A message bus: calls and their answers, signals, and a file that comes with an answer. The layout is the one of the D-Bus
// specification: every number on a multiple of its size, a text with its length before it and a zero behind it.
#pragma once
#include <chrono>
#include <cstdint>
#include <deque>
#include <entropy/error.hpp>
#include <entropy/owned.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace start {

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
    // A list: FILL puts in what is in it. Its length leaves out the gap before a first thing that starts on a multiple of ALIGNED.
    template <class Fill> void list(std::size_t aligned, Fill fill) {
        number(0);
        std::size_t size_at = bytes.size() - 4;
        align(aligned);
        std::size_t begin = bytes.size();
        fill();
        put_size(size_at, bytes.size() - begin);
    }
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
    explicit Unpacker(std::string &&) = delete;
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
    [[nodiscard]] std::size_t place() const { return at; }
private:
    std::optional<std::string_view> piece(std::size_t size) {
        if (at > bytes.size() || bytes.size() - at <= size || bytes[at + size] != '\0') return std::nullopt;
        auto out = bytes.substr(at, size);
        at += size + 1;
        return out;
    }
};

struct Message {
    enum Kind : unsigned char { none, wish, answer, error, signal };
    unsigned char type = none;
    std::uint32_t answers = 0, files = 0;       // the number of the call it is for, and how many files come with it
    std::string path, interface, member, wrong, signature, body;
    entropy::Fd file;
};
// How long the message is that begins with these 16 bytes; nothing when it is none of ours or longer than it may be.
inline constexpr std::size_t message_head = 16;
std::optional<std::size_t> message_size(std::string_view head);
std::optional<Message> message_of(std::string_view whole);

struct Call {
    std::string to, path, interface, member, signature{}, body{};
};

class Bus {
    entropy::Fd fd, came;               // the line, and the last file that came over it
    std::uint32_t last = 1;             // the number of the last call; the first says hello
    std::string rest;                   // heard and not yet taken apart
    std::deque<Message> kept;           // signals that came while we waited for an answer
    explicit Bus(entropy::Fd from) : fd(std::move(from)) {}
    entropy::Result<> fill(std::size_t size, const entropy::Deadline &deadline);
    entropy::Result<Message> message(const entropy::Deadline &deadline);
public:
    // The socket that ADDRESS names ("unix:path=/run/user/1000/bus,guid=..."), or "" for what only a library knows.
    static std::string socket_of(std::string_view address);
    static std::string of_user();
    static std::string of_system();
    static entropy::Result<Bus> open(const std::string &socket, const entropy::Deadline &deadline);
    // The answer. An error of the other side's is an error here.
    entropy::Result<Message> call(const Call &call, const entropy::Deadline &deadline);
    // The next signal, or an error when none came until then.
    entropy::Result<Message> next(const entropy::Deadline &deadline);
    // Signals that fit RULE are for us from here on.
    entropy::Result<> hear(const std::string &rule, const entropy::Deadline &deadline);
};

// Is there somebody on the user's bus who shows notices?
bool notices_ready();
// A property that is a text, a yes and no ("true") or a number of eight bytes, as Get gives it.
entropy::Result<std::string> property(Bus &bus, const std::string &to, const std::string &path, const std::string &interface, const std::string &name, const entropy::Deadline &deadline);

}
