// Author: etonedemid
// DDC/CI: what a monitor understands over the two data wires in its cable. VESA's rules, and of them only what brightness needs.
#pragma once
#include "light.hpp"
#include <array>
#include <chrono>
#include <entropy/files.hpp>
#include <entropy/owned.hpp>
#include <expected>
#include <span>

namespace keys::ddc {

using namespace std::chrono_literals;
using Byte = std::uint8_t;

enum class Fault {
    gone,       // nobody takes the message: asleep, unplugged, or a cable without these wires
    silent,     // "not yet", also after several tries
    garbled,    // every answer came broken
    refused     // the monitor says that it has no such thing
};

constexpr Byte brightness = 0x10;
// A monitor needs this long to have an answer ready, and this long after any message before it takes the next.
constexpr auto think = 40ms, breath = 50ms;

std::array<Byte, 5> question(Byte what);
std::array<Byte, 7> order(Byte what, std::uint16_t level);
constexpr std::size_t answer_size = 11;
std::expected<Range, Fault> answer(std::span<const Byte> bytes, Byte what);

// The wires, or in the tests something that behaves like a monitor.
class Wire {
public:
    Wire() = default;
    Wire(const Wire &) = delete;
    Wire &operator=(const Wire &) = delete;
    virtual ~Wire() = default;
    virtual bool send(std::span<const Byte> bytes) = 0;
    virtual bool receive(std::span<Byte> bytes) = 0;
    virtual void rest(std::chrono::milliseconds time) = 0;
};
std::expected<Range, Fault> ask(Wire &wire, Byte what);
std::expected<void, Fault> tell(Wire &wire, Byte what, std::uint16_t level);

// Does it start as every EDID does, and do its first 128 bytes add up?
bool is_edid(std::string_view bytes);

// The bus /dev/i2c-N of the monitor at this plug. Looked for only on the graphics card that has the plug: on the others sit the memory's chips.
// Nothing when none or more than one fits.
std::optional<long> bus_of(const std::string &monitor, const std::string &sys = "/sys");

// The brightness, over a bus that bus_of() found. One program speaks at a time, and never before the monitor has had its rest.
std::expected<Range, Fault> read(long bus);
std::expected<void, Fault> write(long bus, long level);

}
