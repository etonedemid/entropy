// Author: etonedemid
#include "ddc.hpp"
#include "places.hpp"
#include <algorithm>
#include <cerrno>
#include <entropy/lock.hpp>
#include <entropy/text.hpp>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <numeric>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <thread>

using namespace entropy;

namespace keys::ddc {

namespace {

// The monitor's address, as the wires have it (7 bits) and as it counts in a sum (8). An answer's sum starts with another one.
constexpr std::uint16_t monitor_at = 0x37, edid_at = 0x50;
constexpr Byte to_monitor = 0x6E, from_host = 0x51, in_answers = 0x50;

Byte sum(Byte start, std::span<const Byte> bytes) {
    return std::accumulate(bytes.begin(), bytes.end(), start, [](Byte a, Byte b) { return static_cast<Byte>(a ^ b); });
}
template <std::size_t N> std::array<Byte, N> summed(std::array<Byte, N> message) {
    message.back() = sum(to_monitor, std::span(message).first(N - 1));
    return message;
}
long two(Byte high, Byte low) { return high * 256L + low; }

}

std::array<Byte, 5> question(Byte what) { return summed<5>({from_host, 0x82, 0x01, what, 0}); }
std::array<Byte, 7> order(Byte what, std::uint16_t level) {
    return summed<7>({from_host, 0x84, 0x03, what, static_cast<Byte>(level >> 8U), static_cast<Byte>(level & 0xFFU), 0});
}

std::expected<Range, Fault> answer(std::span<const Byte> bytes, Byte what) {
    // 6E 88 02 RESULT WHAT TYPE MOST MOST NOW NOW SUM, or 6E 80 BE for "nothing to say yet".
    if (bytes.size() < answer_size || bytes[0] != to_monitor) return std::unexpected(Fault::garbled);
    if (bytes[1] == 0x80) return std::unexpected(Fault::silent);
    if (bytes[1] != 0x88 || bytes[2] != 0x02 || bytes[4] != what || sum(in_answers, bytes.first(answer_size - 1)) != bytes[answer_size - 1]) return std::unexpected(Fault::garbled);
    const Range range{.now = two(bytes[8], bytes[9]), .most = two(bytes[6], bytes[7])};
    if (bytes[3] || !range.most) return std::unexpected(Fault::refused);
    return Range{.now = std::min(range.now, range.most), .most = range.most};
}

std::expected<Range, Fault> ask(Wire &wire, Byte what) {
    Fault why = Fault::gone;
    // A slow one gets more time with each try. All of them together stay under a second.
    for (const auto time : {think, think + 20ms, think * 2, think * 3}) {
        if (time != think) wire.rest(breath);
        if (!wire.send(question(what))) { why = Fault::gone; continue; }
        wire.rest(time);
        std::array<Byte, answer_size> bytes{};
        if (!wire.receive(bytes)) { why = Fault::silent; continue; }
        auto said = answer(bytes, what);
        if (said || said.error() == Fault::refused) return said;
        why = said.error();
    }
    return std::unexpected(why);
}

std::expected<void, Fault> tell(Wire &wire, Byte what, std::uint16_t level) {
    // It never says what became of an order, only that it took the bytes.
    for (int tries = 0; tries < 3; ++tries) {
        if (tries) wire.rest(breath);
        if (wire.send(order(what, level))) return {};
    }
    return std::unexpected(Fault::gone);
}

bool is_edid(std::string_view bytes) {
    constexpr std::string_view start("\x00\xFF\xFF\xFF\xFF\xFF\xFF\x00", 8);
    if (bytes.size() < 128 || !bytes.starts_with(start)) return false;
    const auto first = bytes.substr(0, 128);
    return std::accumulate(first.begin(), first.end(), 0U, [](unsigned a, char b) { return a + static_cast<Byte>(b); }) % 256 == 0;
}

namespace {

// One transfer with the device at ADDRESS. NVIDIA's driver did not take the usual call in every version: then the old way.
bool transfer(const Fd &bus, std::uint16_t address, std::span<Byte> bytes, bool in) {
    i2c_msg message{.addr = address, .flags = static_cast<std::uint16_t>(in ? I2C_M_RD : 0), .len = static_cast<std::uint16_t>(bytes.size()), .buf = bytes.data()};
    i2c_rdwr_ioctl_data all{.msgs = &message, .nmsgs = 1};
    if (::ioctl(bus.get(), I2C_RDWR, &all) == 1) return true;
    if (errno != EINVAL && errno != EOPNOTSUPP && errno != ENOTTY) return false;
    // Not by force: a driver of the kernel's that has this address keeps it.
    if (::ioctl(bus.get(), I2C_SLAVE, static_cast<unsigned long>(address))) return false;
    const ssize_t done = in ? ::read(bus.get(), bytes.data(), bytes.size()) : ::write(bus.get(), bytes.data(), bytes.size());
    return done == static_cast<ssize_t>(bytes.size());
}

Fd open_bus(long bus) { return Fd(open_raw(AT_FDCWD, "/dev/i2c-" + std::to_string(bus), O_RDWR | O_NOCTTY)); }

std::string edid_on(long number) {
    const Fd bus = open_bus(number);
    if (!bus) return {};
    std::array<Byte, 1> from{0};
    std::array<Byte, 128> bytes{};
    if (!transfer(bus, edid_at, from, false) || !transfer(bus, edid_at, bytes, true)) return {};
    std::string out;
    std::ranges::transform(bytes, std::back_inserter(out), [](Byte b) { return static_cast<char>(b); });
    return out;
}

// "i2c-11"
std::optional<long> bus_named(std::string_view name) {
    if (!name.starts_with("i2c-")) return std::nullopt;
    name.remove_prefix(4);
    return all_digits(name) && name.size() < 7 ? number<long>(name) : std::nullopt;
}

class Cable : public Wire {
    Fd bus;
public:
    explicit Cable(Fd from) : bus(std::move(from)) {}
    bool send(std::span<const Byte> bytes) override {
        std::array<Byte, 16> copy{};
        if (bytes.size() > copy.size()) return false;
        std::ranges::copy(bytes, copy.begin());
        return transfer(bus, monitor_at, std::span(copy).first(bytes.size()), false);
    }
    bool receive(std::span<Byte> bytes) override { return transfer(bus, monitor_at, bytes, true); }
    void rest(std::chrono::milliseconds time) override { std::this_thread::sleep_for(time); }
};

// Runs WHAT with the bus, alone, and notes when it ended: the monitor's rest is waited for by who comes next, not by who is done.
template <class What> auto alone(long number, const What &what) -> decltype(what(std::declval<Wire &>())) {
    const std::string folder = lock_folder() + "/entropy-brightness", file = folder + "/.bus-" + std::to_string(number);
    (void)make_folders(folder);
    const Deadline deadline(3s);
    auto lock = Lock::take(file, deadline);
    Fd bus = open_bus(number);
    if (!bus) return std::unexpected(Fault::gone);
    // ddcutil's own lock is on the device.
    while (::flock(bus.get(), LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK && !deadline.over()) std::this_thread::sleep_for(5ms);
    Cable cable(std::move(bus));
    if (const auto last = status(file)) {
        const auto then = std::chrono::system_clock::time_point(std::chrono::seconds(last->st_mtim.tv_sec) + std::chrono::microseconds(last->st_mtim.tv_nsec / 1000));
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(then + breath - std::chrono::system_clock::now());
        if (left > 0ms && left <= breath) cable.rest(left);
    }
    auto out = what(cable);
    (void)::utimensat(AT_FDCWD, file.c_str(), nullptr, 0);
    return out;
}

}

std::optional<long> bus_of(const std::string &monitor, const std::string &sys) {
    if (monitor.empty() || monitor.contains('/')) return std::nullopt;
    const std::string cards = sys + "/class/drm/";
    std::vector<std::pair<std::string, std::string>> plugs;       // the card and the plug's folder
    for (const Entry &entry : entries(cards)) {
        const std::size_t dash = entry.name.find('-');
        if (!entry.name.starts_with("card") || dash == std::string::npos || std::string_view(entry.name).substr(dash + 1) != monitor) continue;
        const std::string state = text_of(cards + entry.name + "/status", 64);
        if (trim(state) == "connected") plugs.emplace_back(entry.name.substr(0, dash), cards + entry.name);
    }
    // Two cards may each have a DP-1.
    if (plugs.size() != 1) return std::nullopt;
    const auto &[card, plug] = plugs.front();
    if (const std::string link = link_text(plug + "/ddc"); !link.empty()) return bus_named(base_name(link));

    const std::string edid = text_of(plug + "/edid", 1U << 16U), device = real_path(cards + card + "/device");
    if (!is_edid(edid) || device.empty()) return std::nullopt;
    std::optional<long> found;
    const std::string buses = sys + "/class/i2c-dev/";
    for (const Entry &entry : entries(buses)) {
        const auto number = bus_named(entry.name);
        if (!number || !real_path(buses + entry.name).starts_with(device + "/")) continue;
        if (edid_on(*number) != edid.substr(0, 128)) continue;
        if (found) return std::nullopt;     // two of a kind: who is who?
        found = number;
    }
    return found;
}

std::expected<Range, Fault> read(long bus) {
    return alone(bus, [](Wire &wire) { return ask(wire, brightness); });
}
std::expected<void, Fault> write(long bus, long level) {
    return alone(bus, [level](Wire &wire) { return tell(wire, brightness, static_cast<std::uint16_t>(std::clamp(level, 0L, 65535L))); });
}

}
