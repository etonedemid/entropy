// Author: etonedemid
// What the kernel is asked: routes and addresses (rtnetlink), the Wi-Fi link (nl80211), the radio switches (rfkill), pings.
#pragma once
#include <entropy/error.hpp>
#include <entropy/owned.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace entropy::net {

using Bytes = std::span<const std::byte>;

// A plain number or structure out of BYTES at AT, or nothing when they end before it does.
template <class T> std::optional<T> take(Bytes bytes, std::size_t at = 0) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (at > bytes.size() || bytes.size() - at < sizeof(T)) return std::nullopt;
    std::array<std::byte, sizeof(T)> raw{};
    std::ranges::copy(bytes.subspan(at, sizeof(T)), raw.begin());
    return std::bit_cast<T>(raw);
}
inline std::string text_of_bytes(Bytes bytes) {
    std::string text(bytes.size(), '\0');
    std::ranges::transform(bytes, text.begin(), [](std::byte b) { return std::to_integer<char>(b); });
    return text;
}

// One netlink attribute.
struct Attribute {
    std::uint16_t type;
    Bytes value;
};
std::vector<Attribute> attributes(Bytes bytes);
std::optional<Bytes> attribute(const std::vector<Attribute> &list, std::uint16_t type);

// One netlink message: its type and what follows the header.
struct Message {
    std::uint16_t type;
    Bytes body;
};
std::vector<Message> messages(Bytes bytes);

struct Route {
    std::string device, gateway, source;
};
// The way to ADDRESS ("1.1.1.1" or an IPv6 address), as `ip route get` finds it.
std::optional<Route> route_to(const std::string &address);
// The prefix length of the device's first IPv4 address, "" when it has none.
std::string prefix_of(const std::string &device);

struct Link {
    bool connected = false;
    std::string ssid;                       // the name's bytes, as they are on the air
    std::uint32_t mhz = 0, offset = 0;      // offset in kHz
    std::optional<int> dbm;
    std::optional<std::uint32_t> tx;        // 100 kbit/s
};
// What `iw dev DEVICE link` says. Nothing: the device has no Wi-Fi.
std::optional<Link> wifi_link(const std::string &device);
// The name in an access point's information elements, "" for a hidden one.
std::string ssid_of(Bytes elements);
// A name the way iw prints it: \xNN for what is not plain.
std::string escaped_ssid(std::string_view ssid);
std::string frequency_text(const Link &link);       // "5180.0"
std::string bitrate_text(std::uint32_t tx);         // "866.7 MBit/s"

struct Switch {
    std::uint32_t id;
    std::uint8_t type;
    std::string name;       // hci0, phy0, ..
};
inline constexpr std::uint8_t rfkill_bluetooth = 2;
Result<std::vector<Switch>> switches();
// Blocks or frees one switch, or with no ID all of one type.
Result<> set_switch(std::optional<std::uint32_t> id, std::uint8_t type, bool block);

// The time of one ping of each host, as ping writes it ("0.412", "12.3"), "" when no answer came within a second.
std::vector<std::string> pings(const std::vector<std::string> &hosts);
std::string ping_time(std::uint64_t microseconds);

}
