// Author: etonedemid
// What the firmware, the kernel and the lists of the hardware say, in the words people know.
#pragma once
#include <entropy/text.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace desk {

// A value of entropy.conf: NAME="value".
std::string setting(std::string_view file, std::string_view name);
// Firmware often leaves these as a form nobody filled in: "" then.
std::string filled_in(std::string_view text);
std::string computer(std::string vendor, std::string product);
std::string processor(std::string_view cpuinfo);
// "Corp GA102 [GeForce RTX 3090]" is "Corp GeForce RTX 3090".
std::string card(std::string name);
struct Device {
    unsigned vendor = 0, device = 0;
};
// The names of DEVICES as lspci prints them, out of pci.ids.
std::vector<std::string> card_names(std::string_view ids, const std::vector<Device> &devices);

}
