// Author: etonedemid
// What the About window shows, one "key<TAB>value" line each. Read once per opening.
#include "facts.hpp"
#include "desk.hpp"
#include <algorithm>
#include <array>
#include <entropy/hypr.hpp>
#include <sched.h>
#include <sys/statvfs.h>

using namespace entropy;

namespace desk {

std::string setting(std::string_view file, std::string_view name) {
    std::string found;
    for (std::string_view line : lines(file)) {
        line = trim(line);
        if (!line.starts_with(name) || !line.substr(name.size()).starts_with('=')) continue;
        line.remove_prefix(name.size() + 1);
        if (const char mark = line.empty() ? ' ' : line.front(); mark == '"' || mark == '\'') line = line.substr(1, line.find(mark, 1) == std::string_view::npos ? 0 : line.find(mark, 1) - 1);
        else line = line.substr(0, line.find_first_of(" \t;#"));
        found = line;
    }
    return found;
}

std::string filled_in(std::string_view text) {
    text = first_line(text);
    while (text.ends_with('\n')) text.remove_suffix(1);
    constexpr std::array<std::string_view, 8> empty{"System Product Name", "System manufacturer", "System Version", "Default string", "OEM", "None", "Not Applicable", "INVALID"};
    for (const std::string_view form : {"To Be Filled", "To Be filled", "To be Filled", "To be filled"}) if (text.starts_with(form)) return {};
    return std::ranges::contains(empty, text) ? std::string() : std::string(text);
}

std::string computer(std::string vendor, std::string product) {
    if (product.starts_with(vendor)) vendor.clear();
    std::string out;
    const std::string both = vendor + " " + product;
    for (const auto word : words(both)) (out += out.empty() ? "" : " ") += word;
    std::pair<std::size_t, std::size_t> legal{std::string::npos, 0};
    for (const std::string_view form : {" Inc.", " Co., Ltd.", " COMPUTER INC."}) legal = std::min(legal, {out.find(form), form.size()});
    if (legal.first != std::string::npos) out.erase(legal.first, legal.second);
    constexpr std::string_view msi = "Micro-Star International";
    if (const std::size_t at = out.find(msi); at != std::string::npos) out.replace(at, msi.size(), "MSI");
    return out;
}

std::string processor(std::string_view cpuinfo) {
    std::string name;
    for (const auto line : lines(cpuinfo)) {
        if (!line.starts_with("model name")) continue;
        const std::size_t at = line.find(':');
        if (at == std::string_view::npos || !line.substr(at).starts_with(": ")) continue;
        name = line.substr(at + 2);
        break;
    }
    for (const std::string_view mark : {"(R)", "(TM)", "(tm)"}) replace_all(name, mark, "");
    if (const std::size_t at = name.find(" CPU"); at != std::string::npos) name.erase(at, 4);
    name.resize(std::min(name.find(" @"), name.size()));
    // " 16-Core Processor"
    constexpr std::string_view cores = "-Core Processor";
    if (const std::size_t at = name.find(cores); at != std::string::npos) {
        std::size_t from = at;
        while (from > 0 && is_digit(name[from - 1])) --from;
        if (from < at && from > 0 && name[from - 1] == ' ') name.erase(from - 1, at + cores.size() + 1 - from);
    }
    // " with Radeon Graphics", " w/ Radeon 780M Graphics"
    const std::size_t with = std::min(name.find(" with "), name.find(" w/ ")), last = name.rfind("Graphics");
    if (with != std::string::npos && last != std::string::npos && last > with) name.erase(with, last + 8 - with);
    std::string out;
    for (const char c : name) if (c != ' ' || !out.ends_with(' ')) out += c;
    return out;
}

std::string card(std::string name) {
    if (const std::size_t at = name.find("Corporation "); at != std::string::npos) name.erase(at, 12);
    constexpr std::string_view amd = "Advanced Micro Devices, Inc. [AMD/ATI]";
    if (const std::size_t at = name.find(amd); at != std::string::npos) name.replace(at, amd.size(), "AMD");
    if (name.starts_with("Red Hat, Inc. ")) name.erase(0, 14);
    // The name people know is in the last brackets.
    const std::size_t open = name.rfind('[');
    if (name.ends_with(']') && open != std::string::npos) name = name.substr(0, name.find(' ')) + " " + name.substr(open + 1, name.size() - open - 2);
    return name;
}

std::vector<std::string> card_names(std::string_view ids, const std::vector<Device> &devices) {
    struct Found { std::string vendor, device; };
    std::vector<Found> found(devices.size());
    const auto entry = [](std::string_view line) -> std::optional<std::pair<unsigned, std::string_view>> {
        const auto id = number<unsigned>(line.substr(0, 4), 16);
        if (!id || line.size() < 7 || line.substr(4, 2) != "  ") return std::nullopt;
        return std::pair(*id, line.substr(6));
    };
    bool wanted = false;
    unsigned vendor = 0;
    while (!ids.empty()) {
        const std::string_view line = ids.substr(0, ids.find('\n'));
        ids.remove_prefix(std::min(ids.size(), line.size() + 1));
        if (line.empty() || line.front() == '#') continue;
        if (line.starts_with("C ")) break;                          // the classes come last
        if (line.front() != '\t') {
            const auto one = entry(line);
            wanted = one && std::ranges::contains(devices, one->first, &Device::vendor);
            if (!wanted) continue;
            vendor = one->first;
            for (std::size_t i = 0; i < devices.size(); ++i) if (devices[i].vendor == vendor) found[i].vendor = one->second;
        } else if (wanted && !line.starts_with("\t\t")) {
            const auto one = entry(line.substr(1));
            for (std::size_t i = 0; one && i < devices.size(); ++i) if (devices[i].vendor == vendor && devices[i].device == one->first) found[i].device = one->second;
        }
    }
    const auto hex = [](unsigned id) {
        std::string out;
        for (int shift : {12, 8, 4, 0}) out += std::string_view("0123456789abcdef").at(id >> shift & 15U);
        return out;
    };
    std::vector<std::string> out;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (found[i].vendor.empty()) out.push_back("Device " + hex(devices[i].vendor) + ":" + hex(devices[i].device));
        else out.push_back(found[i].vendor + " " + (found[i].device.empty() ? "Device " + hex(devices[i].device) : found[i].device));
    }
    return out;
}

namespace {

std::vector<std::string> graphics() {
    const std::string bus = "/sys/bus/pci/devices/";
    auto all = entries(bus);
    std::ranges::sort(all, {}, &Entry::name);
    const auto id = [&](const std::string &file) {
        const std::string text = text_of(file, 64);
        const std::string_view hex = trim(text);
        return hex.starts_with("0x") ? number<unsigned>(hex.substr(2), 16).value_or(0) : 0;
    };
    std::vector<Device> devices;
    for (const Entry &one : all) {
        const unsigned kind = id(bus + one.name + "/class") >> 8U;      // a screen's: VGA, 3D, any other
        if (kind == 0x0300 || kind == 0x0302 || kind == 0x0380) devices.push_back({id(bus + one.name + "/vendor"), id(bus + one.name + "/device")});
    }
    if (devices.empty()) return {};
    std::vector<std::string> out;
    for (std::string &name : card_names(text_of("/usr/share/hwdata/pci.ids"), devices)) out.push_back(card(std::move(name)));
    return out;
}

long processors() {
    cpu_set_t ours{};
    return ::sched_getaffinity(0, sizeof ours, &ours) ? ::sysconf(_SC_NPROCESSORS_ONLN) : CPU_COUNT(&ours);
}

std::string memory() {
    const std::string text = text_of("/proc/meminfo", 1U << 16U);
    unsigned long long total = 0, free = 0;
    for (const auto line : lines(text)) {
        const auto parts = words(line);
        if (parts.size() < 2) continue;
        if (parts[0] == "MemTotal:") total = number<unsigned long long>(parts[1]).value_or(0);
        if (parts[0] == "MemAvailable:") free = number<unsigned long long>(parts[1]).value_or(0);
    }
    return std::to_string((total - std::min(free, total)) * 1024) + " " + std::to_string(total * 1024);
}

}

int facts(Words) {
    std::string out;
    const auto say = [&](std::string_view name, std::string_view value) { if (!value.empty()) ((((out += name) += '\t') += value) += '\n'); };
    const std::string conf = text_of("/usr/share/entropy/entropy.conf", 1U << 16U), code = setting(conf, "OS_CODENAME");
    say("version", setting(conf, "OS_VERSION") + (code.empty() ? "" : ", " + code));
    say("author", setting(conf, "OS_AUTHOR"));
    say("tagline", setting(conf, "OS_TAGLINE"));
    const std::string kernel = text_of("/proc/sys/kernel/osrelease", 4096);
    say("kernel", trim(kernel));
    const auto hyprland = hyprland_ask("j/version");
    const auto version = hyprland ? Json::parse(*hyprland) : std::nullopt;
    say("desktop", "Hyprland" + (version && (*version)["version"].is_string() ? " " + (*version)["version"].text : ""));

    const auto firmware = [](const std::string &name) { return filled_in(text_of("/sys/class/dmi/id/" + name, 4096)); };
    std::string vendor = firmware("sys_vendor"), product = firmware("product_name");
    if (vendor == "LENOVO") product = firmware("product_version"), vendor = "Lenovo";
    if (product.empty()) product = firmware("board_name"), vendor = firmware("board_vendor");
    say("computer", computer(vendor, product));
    say("processor", processor(text_of("/proc/cpuinfo")) + " (" + std::to_string(processors()) + ")");
    for (const std::string &one : graphics()) say("graphics", one);
    say("memory", memory());
    struct statvfs disk{};
    if (!::statvfs("/", &disk)) say("disk", std::to_string((disk.f_blocks - disk.f_bfree) * disk.f_frsize) + " " + std::to_string(disk.f_blocks * disk.f_frsize));
    const std::string up = text_of("/proc/uptime", 4096);
    if (const auto seconds = number<long>(std::string_view(up).substr(0, up.find('.')))) say("up", std::to_string(static_cast<long>(::time(nullptr)) - *seconds));
    // The installer writes the machine's number once, at install time.
    if (const auto is = status("/etc/machine-id")) say("installed", std::to_string(is->st_mtim.tv_sec));
    print(out);
    return 0;
}

}
