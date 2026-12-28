// Author: etonedemid
// What more than one command does: the device of a route, the band of the link, the password of a connection.
#pragma once
#include "common.hpp"
#include "kernel.hpp"
#include "nm.hpp"

namespace entropy::net {

inline constexpr std::string_view internet = "1.1.1.1";

inline bool is_wireless(const std::string &device) { return is_folder("/sys/class/net/" + device + "/wireless"); }
// A name of a device that can be part of a path.
inline bool plain_device(const std::string &name) { return !name.empty() && name.size() < 16 && !name.contains('/') && name != "." && name != ".."; }

inline const Device *device_named(const std::vector<Device> &list, const std::string &name) {
    for (const Device &d : list)
        if (d.name == name) return &d;
    return nullptr;
}

struct Band {
    std::string current, selected, available;       // "2.4 5", and selected is "" without a connection
};
// Nothing: no Wi-Fi is connected.
Result<std::optional<Band>> band_status();        // nothing: no Wi-Fi is connected
// Fails with the script's sentences.
Result<> set_band(const std::string &target);

// The password of the active connection of INTERFACE, or the script's complaint. CODE is what the script ends with.
struct Refusal {
    std::string text;
    int code = 1;
};
std::expected<std::string, Refusal> password_of(const std::string &interface);

// Passwords are held: no core dump of this program may have them.
void private_memory();

}
