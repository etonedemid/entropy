// Author: etonedemid
// One entry of the firmware's list, as UEFI keeps it: what `efibootmgr` says about it, without its 20 ms of waiting for each.
#pragma once
#include "letters.hpp"
#include <algorithm>

namespace command {

struct Start {
    std::string id, label, path;
    bool active = false;
};

// Numbers in there are little-endian.
constexpr std::uint32_t little(std::string_view bytes) {
    std::uint32_t out = 0;
    for (std::size_t i = std::min<std::size_t>(bytes.size(), 4); i-- > 0;) out = out << 8 | static_cast<unsigned char>(bytes[i]);
    return out;
}
// UTF-16 up to its 0, or nothing when a letter is not a plain ASCII one.
constexpr std::optional<std::string> narrow(std::string_view wide) {
    std::string out;
    for (; wide.size() >= 2; wide.remove_prefix(2)) {
        const std::uint32_t c = little(wide.substr(0, 2));
        if (!c) return out;
        if (c < 0x20 || c > 0x7e) return std::nullopt;
        out += static_cast<char>(c);
    }
    return out;
}

// The variable Boot####: attributes, the size of the path, the label, the path, and what the program gets. Only the two usual
// kinds: a file on a partition and nothing before it, and a device without a file. Nothing for the rest: efibootmgr knows those.
inline std::optional<Start> entry_of(std::string_view bytes, std::string id) {
    if (bytes.size() < 8) return std::nullopt;
    Start out{std::move(id), {}, {}, (little(bytes) & 1U) != 0};
    const std::size_t size = little(bytes.substr(4, 2));
    std::string_view rest = bytes.substr(6);
    std::size_t end = 0;
    while (end + 1 < rest.size() && little(rest.substr(end, 2))) end += 2;
    if (end + 2 > rest.size()) return std::nullopt;
    auto label = narrow(rest.substr(0, end));
    rest.remove_prefix(end + 2);
    if (!label || rest.size() < size) return std::nullopt;
    out.label = trim(std::string_view(*label));
    std::string file;
    bool disk = false, device = false, ended = false;
    std::string_view data = rest.substr(size);
    for (std::string_view nodes = rest.substr(0, size); !nodes.empty();) {
        const std::size_t length = nodes.size() < 4 ? 0 : little(nodes.substr(2, 2));
        if (length < 4 || length > nodes.size() || ended) return std::nullopt;
        const auto type = static_cast<unsigned char>(nodes[0]), sub = static_cast<unsigned char>(nodes[1]);
        const std::string_view inside = nodes.substr(4, length - 4);
        nodes.remove_prefix(length);
        if (type == 0x7f && sub == 0xff) { ended = true; continue; }
        if (!file.empty()) return std::nullopt;
        if (type == 4 && sub == 1 && inside.size() == 38 && !disk && !device) disk = true;
        else if (type == 4 && sub == 4 && disk) {
            auto name = narrow(inside);
            if (!name || name->empty()) return std::nullopt;
            file = *name;
        } else if (!disk && ((type == 1 && (sub == 1 || sub == 4)) || (type == 2 && sub == 1))) device = true;  // PCI, a vendor's own, ACPI
        else return std::nullopt;
    }
    if (!ended || (file.empty() && disk)) return std::nullopt;
    if (file.empty() || !lower(file).contains(".efi")) return data.contains('.') || !file.empty() ? std::nullopt : std::optional(out);
    // efibootmgr puts a / between the partition and the file. From the first backslash that has ".efi" behind it with no space between.
    std::string text = lower("/" + file);
    std::ranges::replace(text, '/', '\\');
    for (std::size_t at = 0; (at = text.find('\\', at)) != text.npos; ++at) {
        const std::size_t stop = std::min(text.find(' ', at), text.size()), name = text.find(".efi", at + 1);
        if (name == text.npos || name + 4 > stop) continue;
        out.path = text.substr(at, name + 4 - at);
        break;
    }
    return out;
}

}
