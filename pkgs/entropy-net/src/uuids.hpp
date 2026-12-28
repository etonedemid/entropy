// Author: etonedemid
// The names bluetoothctl gives to what a device offers. Made by tests/net names from the installed bluetoothctl.
#pragma once
#include <entropy/text.hpp>
#include <string>

namespace entropy::net {

#include <string_view>
#include "uuids.inc"

// "Audio Sink", or "Vendor specific" and "Unknown" as bluetoothctl says them.
inline std::string uuid_name(std::string_view uuid) {
    const std::string key = "\n" + lower(uuid.ends_with("-0000-1000-8000-00805f9b34fb") && uuid.starts_with("0000") ? uuid.substr(4, 4) : uuid) + " ";
    if (const std::size_t at = uuid_names.find(key); at != std::string_view::npos) {
        const std::string_view rest = uuid_names.substr(at + key.size());
        return std::string(rest.substr(0, rest.find('\n')));
    }
    return key.size() == 38 ? "Vendor specific" : "Unknown";
}

}
