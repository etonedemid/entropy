// Author: etonedemid
// The lid, the kind of computer and the plugs, from /sys and /proc, as entropy-hw-laptop, -laptop-closed and -external-monitors read them.
#pragma once
#include "helper.hpp"

namespace entropy::session {

inline std::string place(const char *variable, const char *usual) {
    std::string out = environment(variable);
    return out.empty() ? usual : out;
}
inline std::vector<std::string> lids() {
    std::vector<std::string> out;
    std::string at = place("ENTROPY_ACPI_LID_PATH", "/proc/acpi/button/lid");
    for (const Entry &e : entries(at)) if (std::string file = at + "/" + e.name + "/state"; exists(file)) out.push_back(std::move(file));
    return out;
}
// A switch that says "lid": bit 0 of the last word.
inline bool lid_switch() {
    std::string at = place("ENTROPY_INPUT_CLASS_PATH", "/sys/class/input");
    return std::ranges::any_of(entries(at), [&](const Entry &e) {
        std::string text = text_of(at + "/" + e.name + "/capabilities/sw", 4096);
        auto all = words(text);
        return !all.empty() && number<std::uint64_t>(all.back(), 16).value_or(0) & 1;
    });
}
inline bool laptop() {
    if (!lids().empty() || lid_switch()) return true;
    std::string kind = text_of(place("ENTROPY_DMI_CHASSIS_TYPE_PATH", "/sys/class/dmi/id/chassis_type"), 64);
    constexpr std::array<std::string_view, 7> kinds{"8", "9", "10", "14", "30", "31", "32"};
    return std::ranges::find(kinds, trim(kind)) != kinds.end();
}
inline bool lid_shut() {
    auto all = lids();
    if (!all.empty()) return std::ranges::any_of(all, [](const std::string &file) { return text_of(file, 4096).contains("closed"); });
    if (!lid_switch()) return false;
    auto bus = Bus::open(true);     // elsewhere only logind knows
    if (!bus) return false;
    auto answer = bus->ask(get_property(*bus, logind, "LidClosed"), ms(2000));
    if (!answer) return false;
    Reader r = answer->read();
    return r.into('v', "b") && r.flag();
}

struct Plug {
    std::string kind, name;     // "USB" and "USB-1"
};
// What is plugged in, by the names Hyprland gives: card2-USB-2 is USB-2.
inline std::vector<Plug> plugs() {
    std::vector<Plug> out;
    std::string at = place("ENTROPY_DRM_PATH", "/sys/class/drm");
    for (const Entry &e : entries(at)) {
        std::size_t dash = e.name.find('-');
        if (!e.name.starts_with("card") || dash == std::string::npos) continue;
        std::string text = text_of(at + "/" + e.name + "/status", 64), name = e.name.substr(dash + 1);
        if (trim(text) == "connected") out.push_back({name.substr(0, name.rfind('-')), name});
    }
    return out;
}
inline bool outer_plugged() {
    return std::ranges::any_of(plugs(), [](const Plug &p) { return p.kind != "eDP" && p.kind != "LVDS" && p.kind != "DSI"; });
}
// Of the kinds that logind does not count as a screen, so that it would put a computer in use to sleep.
inline std::vector<std::string> uncounted() {
    std::vector<std::string> out;
    for (const Plug &p : plugs()) if (p.kind == "USB" || p.kind == "Unknown" || p.kind == "DVI-A" || p.kind == "Composite") out.push_back(p.name);
    return out;
}

}
