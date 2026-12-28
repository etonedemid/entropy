// Author: etonedemid
// PulseAudio's own protocol, as PipeWire speaks it: what the shell has to know of outputs and their ports. Every value has a letter
// before it that says its kind; the high byte of a number comes first. Everything read here comes from outside.
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace feed::sound {

inline constexpr std::uint32_t version = 35, nobody = 0xffffffff, longest = 4U << 20U;
inline constexpr std::size_t frame_head = 20;

namespace word {
enum : std::uint32_t { error = 0, reply = 2, authenticate = 8, set_name = 9, list_sinks = 22, subscribe = 35, event = 66 };
}

struct Port {
    std::string name{}, description{};
    std::uint32_t type = 0;
};
struct Sink {
    std::string name{};
    std::string port{};         // the one in use
    std::vector<Port> ports{};
};

class Reader {
    std::string_view rest;
public:
    explicit Reader(std::string_view from) : rest(from) {}
    [[nodiscard]] bool empty() const { return rest.empty(); }
    std::optional<std::string_view> piece(std::size_t size);
    std::optional<std::uint32_t> plain();
    bool is(char kind);
    std::optional<std::uint32_t> number() { return is('L') ? plain() : std::nullopt; }
    std::optional<std::uint32_t> count();
    // A text, or none at all, which is "".
    std::optional<std::string> text();
    // Names and values that are not wanted here.
    bool skip_list();
    // KIND and SIZE bytes.
    bool skip(char kind, std::size_t size) { return is(kind) && piece(size); }
};

void put_number(std::string &out, std::uint32_t value);
void put(std::string &out, std::uint32_t value);
std::string framed(std::uint32_t command, std::uint32_t number, std::string_view body);

// The first message of BYTES. "more": the rest of it is still to come.
struct Frame {
    std::uint32_t channel = 0, command = 0, number = 0;
    std::string_view body{};    // looks into the text it was taken from
    std::size_t size = 0;       // with its head
};
enum class Cut : unsigned char { whole, more, broken };
Cut cut(std::string_view bytes, Frame &out);

// The answer to list_sinks, for a server of VERSION. Nothing when it is something else.
std::optional<std::vector<Sink>> sinks_in(std::string_view body, std::uint32_t version);
// In the words of `pactl --format=json list sinks`, as far as the shell reads them.
std::string json_of(const std::vector<Sink> &sinks);

}
