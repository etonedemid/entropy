// Author: etonedemid
// entropy-hw-*: the computer, out of the values that /sys and /proc keep. Never lspci or a camera where a kept value answers:
// reading a sleeping device's own space wakes it (intel-ptl needs a name, and asks lspci for that one device, as the script did).
#include "facts.hpp"
#include <entropy/hypr.hpp>
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <fnmatch.h>
#include <sys/utsname.h>
#include <thread>

using namespace entropy;

namespace facts {
namespace {

std::string cat(const std::string &path) { return text_in(path).value_or(std::string()); }
std::string head_of(const std::string &path) {
    const std::string text = cat(path);
    return std::string(first_line(text));
}
bool readable(const std::string &path) { return may(path, R_OK); }
std::string pci_path() { return or_else("ENTROPY_PCI_DEVICES_PATH", "/sys/bus/pci/devices"); }
std::string vendor_of() { return cat("/sys/class/dmi/id/sys_vendor"); }
std::string name_of(const std::string &path) { return std::string(base_name(path)); }

// A display controller of VENDOR (any with ""): does ONE say yes of it?
template <class F> bool display(std::string_view vendor, F one) {
    for (const auto &device : each(pci_path())) {
        if (!vendor.empty() && cat(device + "/vendor") != vendor) continue;
        if (cat(device + "/class").starts_with("0x03") && one(device)) return true;
    }
    return false;
}
long long device_id(const std::string &device) { return shell_number(cat(device + "/device")).value_or(0); }

int dmi_code(const std::string &pattern) { return grep_code(pattern, {"/sys/class/dmi/id/product_name", "/sys/class/dmi/id/product_family"}, true); }
// `entropy-hw-match PATTERN && ...`: grep's 2 for a file that is not there goes out as it is.
// The two neighbors the model checks ask.
int model(const std::string &pattern) { return neighbor("hw-match", hw_match, {pattern}).code; }
bool panther_lake() { return !neighbor("hw-intel-ptl", hw_intel_ptl).code; }
Reply dmi_and(const std::string &pattern) {
    if (const int code = model(pattern)) return {code, {}};
    return yes(panther_lake());
}

bool intel_ptl() {
    for (const auto &device : each(pci_path())) {
        if (!readable(device + "/vendor") || !readable(device + "/class")) continue;
        if (cat(device + "/vendor") != "0x8086" || !cat(device + "/class").starts_with("0x03")) continue;
        if (lower(ask({"lspci", "-s", name_of(device)}, seconds(10), true).text).contains("panther lake")) return true;
    }
    return false;
}

std::string_view intel_driver(long long n) {
    auto in = [n](long long first, long long last) { return n >= first && n <= last; };
    constexpr std::string_view old = "libva-intel-driver", media = "intel-media-driver";
    if (in(0x22b0, 0x22b3) || in(0x2a40, 0x2a4f) || in(0x2e00, 0x2e9f)) return old;
    if (in(0x0040, 0x004f) || in(0x0100, 0x016f) || in(0x0f31, 0x0f33)) return old;
    if (in(0x0400, 0x042f) || in(0x0a00, 0x0a2f) || in(0x0c00, 0x0c2f) || in(0x0d00, 0x0d2f)) return old;
    if (in(0x1600, 0x16ff) || n == 0x0a84) return media;
    if (in(0x2500, 0x29ff) || in(0x2a00, 0x2a1f) || in(0x3500, 0x35ff) || in(0x4100, 0x41ff) || in(0x8100, 0x81ff) || in(0xa000, 0xa0ff)) return {};
    return n >= 0x1900 ? media : std::string_view();
}

// What Hyprland has for input devices, as `hyprctl devices -j`. Nothing where it cannot be asked.
std::optional<Json> devices() {
    if (!systems("hyprctl")) return Json::parse(ask({"hyprctl", "devices", "-j"}, seconds(10), true).text);
    return Json::parse(hyprland_ask("j/devices").value_or(std::string()));
}
// The names of one list of devices; "" for one without a name.
std::vector<std::string> names_in(const Json &all, std::string_view list) {
    std::vector<std::string> out;
    if (const Json &found = all[list]; found.type == Json::Array)
        for (const auto &one : found.items) out.push_back(one["name"].is_string() ? one["name"].text : std::string());
    return out;
}

bool udev_touchpad(const std::string &event, const std::string &data_path) {
    if (readable(event + "/dev"))
        if (const std::string id = head_of(event + "/dev"); !id.empty())
            if (const std::string data = data_path + "/c" + id; readable(data)) {
                const std::string text = cat(data);
                return std::ranges::contains(lines(text), std::string_view("E:ID_INPUT_TOUCHPAD=1"));
            }
    const std::string said = ask({"udevadm", "info", "--query=property", event}).text;      // without the data's "E:"
    return std::ranges::contains(lines(said), std::string_view("ID_INPUT_TOUCHPAD=1"));
}

milliseconds pause_of(const std::string &text) {
    const auto value = number<double>(text);
    return milliseconds(value && *value >= 0 ? static_cast<long long>(std::min(*value, 10.0) * 1000) : 0);
}
int tries_of(const char *name) { return static_cast<int>(std::clamp<long long>(shell_number(or_else(name, "50")).value_or(0), 0, 10000)); }

}

std::string machine() {
    if (::geteuid() && !systems("uname")) return ask({"uname", "-m"}, seconds(10), true).text;
    utsname at{};
    return ::uname(&at) ? std::string() : std::string(static_cast<const char *>(at.machine));
}

Reply hw_aarch64(Words) { return yes(machine() == "aarch64"); }
Reply hw_x86(Words) { return yes(machine() == "x86_64"); }

Reply hw_match(Words words) { return {dmi_code(words.empty() ? std::string() : words.front()), {}}; }

Reply hw_device_tree(Words words) {
    std::vector<std::string> sources{"/proc/device-tree/compatible", "/sys/firmware/devicetree/base/compatible"};
    const std::string proc = environment("ENTROPY_PROC_ROOT"), sys = environment("ENTROPY_SYS_ROOT");
    if (::geteuid() && !(proc + sys + environment("ENTROPY_IMAGE_ROOT")).empty()) {
        sources.clear();
        if (!proc.empty()) sources.push_back(proc + "/device-tree/compatible");
        if (!sys.empty()) sources.push_back(sys + "/firmware/devicetree/base/compatible");
    }
    for (const auto &source : sources) {
        if (!readable(source)) continue;
        const std::string text = text_of(source, text_limit);
        for (std::string_view rest = text; !rest.empty();) {
            const std::size_t end = rest.find('\0');
            const std::string entry = lower(rest.substr(0, end));
            if (std::ranges::any_of(words, [&](const auto &wanted) { return lower(wanted) == entry; })) return yes(true);
            rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        }
        break;
    }
    return yes(false);
}

Reply hw_amd_gfx6_8(Words) {
    constexpr auto ranges = std::to_array<std::pair<int, int>>({{0x1304, 0x131d}, {0x6600, 0x666f}, {0x6780, 0x683f}, {0x6900, 0x699f}, {0x6fdf, 0x6fdf}, {0x7300, 0x730f}, {0x9830, 0x98e4}});
    for (const auto &device : each(pci_path())) {
        if (!readable(device + "/vendor") || !readable(device + "/device") || !readable(device + "/class")) continue;
        if (cat(device + "/vendor") != "0x1002" || !cat(device + "/class").starts_with("0x03")) continue;
        if (!link_text(device + "/driver").ends_with("/amdgpu")) continue;
        const long long id = device_id(device);
        if (std::ranges::any_of(ranges, [id](const auto &r) { return id >= r.first && id <= r.second; })) return yes(true);
    }
    return yes(false);
}

Reply hw_rog(Words) { return vendor_of() == "ASUSTeK COMPUTER INC." ? Reply{grep_code("ROG", {"/sys/class/dmi/id/product_family"}), {}} : yes(false); }
Reply hw_razer(Words) { return yes(vendor_of() == "Razer"); }
Reply hw_surface(Words) { return vendor_of() == "Microsoft Corporation" ? Reply{model("Surface"), {}} : yes(false); }
Reply hw_framework16(Words) { return vendor_of() == "Framework" ? Reply{model("Laptop 16"), {}} : yes(false); }
Reply hw_expertbook(Words) { return dmi_and("B9406"); }
Reply hw_zenbook(Words) { return dmi_and("ux5406aa"); }
Reply hw_haptic_touchpad(Words) {
    const std::string i2c = or_else("ENTROPY_I2C_DEVICES_PATH", "/sys/bus/i2c/devices");
    if (const int code = model("XPS")) return {code, {}};
    return yes(there(i2c + "/i2c-VEN_06CB:00") || there(i2c + "/i2c-DELL06CB:00"));
}
Reply hw_xps_oled(Words) {
    if (const int code = model("XPS")) return {code, {}};
    if (!panther_lake()) return yes(false);
    // od reads the panels' files as one and shows the two bytes after the first eight.
    std::string all;
    for (const auto &file : glob("/sys/class/drm/card*-eDP-*/edid")) all += text_of(file, 1U << 16U);
    return yes(all.size() >= 10 && all.substr(8, 2) == "\x30\xe4");
}
Reply hw_camlink(Words) { return {grep_code("^Cam Link 4K$", glob("/sys/bus/usb/devices/*/product")), {}}; }

bool external_monitor() {
    for (const auto &status_file : glob(or_else("ENTROPY_DRM_PATH", "/sys/class/drm") + "/card*-*/status")) {
        if (!readable(status_file)) continue;
        const std::string connector = name_of(std::string(folder_of(status_file)));
        auto built_in = [&](std::string_view kind) { const std::size_t at = connector.find(kind); return at != std::string::npos && at + kind.size() < connector.size(); };
        if (built_in("-eDP-") || built_in("-LVDS-") || built_in("-DSI-")) continue;
        if (cat(status_file) == "connected") return true;
    }
    return false;
}
Reply hw_external_monitors(Words) { return yes(external_monitor()); }
Reply hw_clamshell(Words) { return yes(!ask({"entropy-hw-laptop-closed"}, seconds(10), true).code && !neighbor("hw-external-monitors", hw_external_monitors).code); }

Reply hw_pci(Words words) {
    List classes, targets;
    if (!words.empty() && words.front() == "--class") {
        if (words.size() < 2) return {2, {}};
        const std::string all = lower(words[1]);
        for (std::string_view rest = all; !rest.empty();) {
            const std::size_t comma = rest.find(',');
            classes.emplace_back(rest.substr(0, comma));
            rest.remove_prefix(comma == std::string_view::npos ? rest.size() : comma + 1);
        }
        words = words.subspan(2);
    }
    if (words.empty()) return {2, {}};
    for (const auto &word : words) targets.push_back(lower(word));
    auto bare = [](std::string text) { if (text.starts_with("0x")) text.erase(0, 2); return lower(text); };
    for (const auto &device : each(pci_path())) {
        if (!readable(device + "/vendor") || !readable(device + "/device")) continue;
        if (!classes.empty()) {
            if (!readable(device + "/class")) continue;
            const std::string kind = bare(cat(device + "/class"));
            if (std::ranges::none_of(classes, [&](const std::string &prefix) { return kind.starts_with(prefix.starts_with("0x") ? prefix.substr(2) : prefix); })) continue;
        }
        const std::string vendor = bare(cat(device + "/vendor")), id = bare(cat(device + "/device"));
        for (const auto &spec : targets)
            if (spec == vendor + ":*" || spec == vendor + ":" + id) return yes(true);
    }
    return yes(false);
}
Reply hw_facetimehd(Words) { return neighbor("hw-pci", hw_pci, {"14e4:1570"}); }
Reply hw_intel_sof(Words) { return neighbor("hw-pci", hw_pci, {"--class", "040100,040380", "8086:*"}); }

Reply hw_fingerprint(Words) {
    const std::string usb = or_else("ENTROPY_USB_DEVICES_PATH", "/sys/bus/usb/devices");
    const std::string readers = "/usr/share/entropy-platform/fingerprint-readers";
    const std::string listed = readable(readers) ? text_of(readers, text_limit) : std::string();
    for (std::string_view one : lines(listed)) {
        const auto parts = words(one);
        if (parts.size() != 2 || !parts.at(0).starts_with('/')) continue;
        for (const auto &file : glob(std::string(parts.at(0))))
            if (readable(file) && cat(file) == parts.at(1)) return yes(true);
    }
    // libfprint drives its readers from userspace: a real one has no kernel driver but usbfs.
    auto driven = [](const std::string &device) {
        for (const auto &face : glob(device + "/*:*")) {
            if (!there(face + "/driver")) continue;
            const std::string driver = real_path(face + "/driver");
            if (base_name(driver) != "usbfs") return true;
        }
        return false;
    };
    constexpr std::string_view vendors = " 27c6 138a 06cb 08ff 1c7a 147e 2808 ";
    for (const auto &device : each(usb)) {
        if (readable(device + "/product")) {
            const std::string product = lower(cat(device + "/product"));
            if (product.contains("fingerprint") || product.contains("biometric") || product.contains("elan:arm-m4") || product.starts_with("fpc ")) return yes(true);
        }
        if (readable(device + "/idVendor") && vendors.contains(" " + cat(device + "/idVendor") + " ") && !driven(device)) return yes(true);
    }
    return yes(false);
}

Reply hw_hybrid_gpu(Words) {
    auto two = [] {
        int count = 0;
        for (const auto &device : each(pci_path()))
            if (readable(device + "/class") && cat(device + "/class").starts_with("0x03")) ++count;
        return count >= 2;
    };
    if (!has_command("supergfxctl")) return yes(two());
    // A wedged supergfxd blocks its clients for ever.
    auto answer = run({.words = {"supergfxctl", "-s"}, .time = seconds(1), .answer = true});
    if (!answer) return yes(two());
    const std::string &modes = answer->text;
    for (std::size_t at = 0; (at = modes.find("Hybrid", at)) != std::string::npos; at += 6)
        if ((!at || !is_word(modes.at(at - 1))) && (at + 6 >= modes.size() || !is_word(modes.at(at + 6)))) return yes(true);
    return yes(false);
}

Reply hw_intel(Words) {
    const std::string info = text_of("/proc/cpuinfo", text_limit);
    for (std::string_view one : lines(info)) {
        if (!one.contains("vendor_id")) continue;
        std::string value(one);
        if (const std::size_t colon = value.find(':'); colon != std::string::npos) value = value.substr(colon + 1, value.find(':', colon + 1) - colon - 1);
        std::erase(value, ' ');
        return yes(value == "GenuineIntel");
    }
    return yes(false);
}
Reply hw_intel_ptl(Words) { return yes(intel_ptl()); }

Reply hw_intel_vaapi(Words) {
    bool media = false, old = false;
    for (const auto &device : each(pci_path())) {
        if (!readable(device + "/vendor") || !readable(device + "/class") || !readable(device + "/device")) continue;
        if (cat(device + "/vendor") != "0x8086" || !cat(device + "/class").starts_with("0x03")) continue;
        const std::string id = cat(device + "/device");
        if (id.size() < 3 || !id.starts_with("0x") || !std::ranges::all_of(id.substr(2), [](char c) { return hex_digit(c) >= 0; })) continue;
        const std::string_view driver = intel_driver(shell_number(id).value_or(-1));
        media = media || driver.starts_with("intel");
        old = old || driver.starts_with("libva");
    }
    Reply reply = yes(media || old);
    if (media) reply.out += "intel-media-driver\n";
    if (old) reply.out += "libva-intel-driver\n";
    return reply;
}

Reply hw_laptop(Words) {
    const std::string lid = or_else("ENTROPY_ACPI_LID_PATH", "/proc/acpi/button/lid"), input = or_else("ENTROPY_INPUT_CLASS_PATH", "/sys/class/input");
    for (const auto &state_file : glob(lid + "/*/state"))
        if (there(state_file)) return yes(true);
    for (const auto &switches : glob(input + "/*/capabilities/sw")) {
        if (!readable(switches)) continue;
        const std::string text = cat(switches);
        const auto parts = words(first_line(text));
        if (parts.empty() || !std::ranges::all_of(parts.back(), [](char c) { return hex_digit(c) >= 0; })) continue;
        if (hex_digit(parts.back().back()) & 1) return yes(true);
    }
    const std::string chassis = cat(or_else("ENTROPY_DMI_CHASSIS_TYPE_PATH", "/sys/class/dmi/id/chassis_type"));
    constexpr auto portable = std::to_array<std::string_view>({"8", "9", "10", "14", "30", "31", "32"});
    return yes(std::ranges::contains(portable, trim(first_line(chassis))));
}

Reply hw_nvidia(Words) { return yes(display("0x10de", [](const std::string &) { return true; })); }
Reply hw_nvidia_gsp(Words) { return yes(display("0x10de", [](const std::string &d) { return device_id(d) >= 0x1e00; })); }
Reply hw_nvidia_without_gsp(Words) { return yes(display("0x10de", [](const std::string &d) { const long long id = device_id(d); return id >= 0x1340 && id < 0x1e00; })); }
Reply hw_nvidia_display(Words) {
    bool nvidia = false, other = false;
    display("", [&](const std::string &device) {
        if (is_file(device + "/boot_vga") && shell_number(cat(device + "/boot_vga")) == 1) (cat(device + "/vendor") == "0x10de" ? nvidia : other) = true;
        return false;
    });
    return yes(nvidia || !other);
}

Reply hw_touchpad(Words) {
    List mice;
    if (const auto all = devices()) mice = names_in(*all, "mice");
    std::string device;
    for (const auto &mouse : mice) {
        const std::string low = lower(mouse);
        if (low.starts_with("iptsd-virtual-touchpad")) { device = mouse; break; }
        if (device.empty() && (low.contains("touchpad") || low.contains("trackpad"))) device = mouse;
    }
    if (device.empty() && !mice.empty()) {
        const std::string input = or_else("ENTROPY_INPUT_CLASS_PATH", "/sys/class/input"), data = or_else("ENTROPY_UDEV_DATA_PATH", "/run/udev/data");
        for (const auto &event : glob(input + "/event*")) {
            if (!readable(event + "/device/name")) continue;
            std::string name = lower(cat(event + "/device/name"));
            for (char &c : name)
                if (c == ' ' || c == ',' || c == '\n') c = '-';
            auto numbered = [&](const std::string &mouse) {
                if (mouse == name) return true;
                return mouse.starts_with(name + "-") && mouse.size() > name.size() + 1 && std::ranges::all_of(mouse.substr(name.size() + 1), is_digit);
            };
            const auto found = std::ranges::find_if(mice, numbered);
            if (found == mice.end() || !udev_touchpad(event, data)) continue;
            device = *found;
            break;
        }
    }
    return device.empty() ? yes(false) : line(device);
}

Reply hw_touchscreen(Words) {
    const auto all = devices();
    if (!all) return yes(false);
    const List touch = names_in(*all, "touch"), tablets = names_in(*all, "tablets");
    List order;
    for (const auto &name : touch)
        if (name.starts_with("iptsd-virtual-touchscreen")) order.push_back(name);
    order.insert(order.end(), touch.begin(), touch.end());
    order.insert(order.end(), tablets.begin(), tablets.end());
    return order.empty() || order.front().empty() ? yes(false) : line(order.front());
}

Reply hw_vm(Words) { return {ask({"systemd-detect-virt", "--vm", "--quiet"}, seconds(10), true).code, {}}; }

Reply hw_vulkan(Words) {
    for (const auto &entry : entries(std::string("/usr/share/vulkan/icd.d")))
        if (entry.name.ends_with(".json")) return yes(true);
    return yes(false);
}

std::optional<bool> webcam_seen() {
    const std::string classes = or_else("ENTROPY_V4L_CLASS_PATH", "/sys/class/video4linux"), data_path = or_else("ENTROPY_UDEV_DATA_PATH", "/run/udev/data"),
                      dev = or_else("ENTROPY_DEV_PATH", "/dev");
    const auto nodes = glob(classes + "/video*");
    if (nodes.empty()) return false;
    for (const auto &node : nodes) {
        if (!there(node + "/device") || !readable(node + "/dev")) continue;
        // A Snapdragon's raw stages say capture too and give no picture.
        if (link_text(node + "/device/driver").ends_with("/qcom-camss")) continue;
        const std::string device = dev + "/" + name_of(node);
        if (!may(device, R_OK) || !may(device, W_OK)) continue;
        const std::string data = data_path + "/c" + cat(node + "/dev");
        if (!readable(data)) continue;
        const std::string text = cat(data);
        constexpr std::string_view key = "E:ID_V4L_CAPABILITIES=";
        for (std::string_view one : lines(text))
            if (one.starts_with(key)) {
                if (one.substr(key.size()).contains(":capture:")) return true;
                break;
            }
    }
    return std::nullopt;
}
Reply hw_webcam(Words) {
    if (const auto seen = webcam_seen()) return yes(*seen);
    return yes(!ask({"entropy-capture-webcam-list"}, seconds(20), true).text.empty());
}

Reply battery_present(Words) {
    for (const auto &battery : each(or_else("ENTROPY_POWER_SUPPLY_PATH", "/sys/class/power_supply"))) {
        if (!readable(battery + "/present") || cat(battery + "/present") != "1") continue;
        if (!readable(battery + "/type") || cat(battery + "/type") != "Battery") continue;
        // A wireless mouse's battery is scoped Device.
        if (readable(battery + "/scope") && cat(battery + "/scope") == "Device") continue;
        return yes(true);
    }
    return yes(false);
}

// The scripts wait with `sleep`, and a test counts those: a stand-in for it is asked, the real one is not started.
void pause(milliseconds time, const std::string &written) {
    if (systems("sleep")) std::this_thread::sleep_for(time);
    else (void)ask({"sleep", written}, seconds(10));
}

Reply hw_wait_soundwire(Words) {
    const std::string path = or_else("ENTROPY_SOUNDWIRE_DEVICES_PATH", "/sys/bus/soundwire/devices");
    const int tries = tries_of("ENTROPY_SOUNDWIRE_TRIES");
    const milliseconds delay = pause_of(or_else("ENTROPY_SOUNDWIRE_DELAY", "0.1"));
    if (!is_folder(path)) return yes(true);
    const Deadline deadline(seconds(60));
    for (int attempt = 0; attempt < tries && !deadline.over(); ++attempt) {
        bool found = false, waiting = false;
        for (const auto &device : glob(path + "/sdw:*")) {
            if (!is_folder(device) || (!there(device + "/driver") && !is_link(device + "/driver"))) continue;
            found = true;
            const std::string said = readable(device + "/status") ? head_of(device + "/status") : std::string();
            const std::string number_text = readable(device + "/device_number") ? head_of(device + "/device_number") : std::string("0");
            const bool numbered = !number_text.empty() && std::ranges::all_of(number_text, is_digit) && number_text.find_first_not_of('0') != std::string::npos;
            if ((said != "Attached" && said != "Alert") || !numbered) { waiting = true; break; }
        }
        if (!found || !waiting) break;
        if (attempt + 1 < tries) pause(delay, or_else("ENTROPY_SOUNDWIRE_DELAY", "0.1"));
    }
    return yes(true);
}

Reply hw_wait_camera(Words) {
    const std::string media = or_else("ENTROPY_MEDIA_DEVICES_PATH", "/dev"), i2c = or_else("ENTROPY_I2C_DEVICES_PATH", "/sys/bus/i2c/devices");
    const int tries = tries_of("ENTROPY_CAMERA_ACCESS_TRIES");
    const bool snapdragon = !neighbor("hw-aarch64-qualcomm", hw_qualcomm).code;
    const Deadline deadline(seconds(60));
    auto step = [] { pause(milliseconds(100), "0.1"); };
    List devices_of, sensors;
    if (snapdragon)
        for (const auto &device : glob(media + "/media*"))
            if (there(device) && !is_folder(device) && ask({"udevadm", "info", "--query=property", "--property=CURRENT_TAGS", "--value", device}, seconds(10), true).text.contains(":uaccess:"))
                devices_of.push_back(device);
    int attempt = 0;
    for (; attempt < tries && !deadline.over(); ++attempt) {
        if (std::ranges::all_of(devices_of, [](const std::string &d) { return may(d, R_OK) && may(d, W_OK); })) break;
        step();
    }
    if (snapdragon)
        for (const auto &client : glob(i2c + "/*-*")) {
            const std::string node = real_path(client + "/of_node");
            if (::fnmatch("*/cci@*/*", node.c_str(), 0) == 0 && is_folder(node + "/port")) sensors.push_back(client);
        }
    for (; attempt < tries && !deadline.over(); ++attempt) {
        if (std::ranges::all_of(sensors, [](const std::string &s) { return !glob(s + "/video4linux/v4l-subdev*").empty(); })) break;
        step();
    }
    return yes(true);
}

Reply hw_recover_monitor(Words) {
    const std::string toggle = state("toggles/hypr/internal-monitor-disable.lua");
    if (is_file(toggle) && neighbor("hw-external-monitors", hw_external_monitors).code && ::unlink(toggle.c_str()) && errno != ENOENT) {
        note("rm: cannot remove '" + toggle + "': " + std::generic_category().message(errno));
        return yes(false);
    }
    return yes(true);
}

}
