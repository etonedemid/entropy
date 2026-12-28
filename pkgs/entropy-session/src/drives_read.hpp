// Author: etonedemid
// UDisks' names: /org/freedesktop/UDisks2/block_devices/dm_2d7 is dm-7.
#pragma once
#include <entropy/text.hpp>

namespace entropy::session {

inline constexpr std::string_view block_devices = "/org/freedesktop/UDisks2/block_devices/";

inline std::string device_name(std::string_view path) {
    std::string_view rest = path.substr(path.rfind('/') + 1);
    std::string out;
    while (!rest.empty()) {
        int high = rest.size() > 2 ? hex_digit(rest[1]) : -1, low = rest.size() > 2 ? hex_digit(rest[2]) : -1;
        if (rest.front() == '_' && high >= 0 && low >= 0) { out += static_cast<char>(high * 16 + low); rest.remove_prefix(3); }
        else { out += rest.front(); rest.remove_prefix(1); }
    }
    return out.contains('/') || out.contains('\0') ? std::string() : out;     // it is to be one name in /dev
}

}
