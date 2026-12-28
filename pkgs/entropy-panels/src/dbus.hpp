// Author: etonedemid
// The message bus, for the calls to the power daemons and logind (from entropy-keys' own, with answers of any shape).
#pragma once
#include <cstdint>
#include <entropy/error.hpp>
#include <entropy/json.hpp>
#include <entropy/owned.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace panels {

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
    void put_size(std::size_t at, std::size_t size) {
        for (unsigned i = 0; i < 4; ++i) bytes.at(at + i) = static_cast<char>(static_cast<unsigned char>(size >> (8 * i) & 0xffU));
    }
};

struct Message {
    unsigned char type = 0;             // 2: the answer, 3: an error
    std::uint32_t answers = 0;          // the number of the call it is for
    std::string error, signature, body;
};
inline constexpr std::size_t message_head = 16;
std::optional<std::size_t> message_size(std::string_view head);
std::optional<Message> message_of(std::string_view whole);
// The values of a body as a list: a dictionary is an object, a variant is what it holds.
std::optional<Json> values_of(std::string_view signature, std::string_view body);

class Bus {
    entropy::Fd fd;
    std::string rest;
    std::uint32_t sent = 0;
    explicit Bus(entropy::Fd from) : fd(std::move(from)) {}
    entropy::Result<Message> answer(std::uint32_t to, const entropy::Deadline &deadline);
public:
    // The system's bus, or the one that DBUS_SYSTEM_BUS_ADDRESS names.
    static entropy::Result<Bus> system(const entropy::Deadline &deadline);
    // The values of the answer; an error of the other side's is an error here.
    entropy::Result<Json> call(std::string_view to, std::string_view path, std::string_view interface, std::string_view member, std::string_view signature,
                               const std::string &body, const entropy::Deadline &deadline);
    // One property of an object, or all of them.
    entropy::Result<Json> property(std::string_view to, std::string_view path, std::string_view interface, std::string_view name, const entropy::Deadline &deadline);
    entropy::Result<Json> properties(std::string_view to, std::string_view path, std::string_view interface, const entropy::Deadline &deadline);
};

}
