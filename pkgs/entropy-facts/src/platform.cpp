// Author: etonedemid
// entropy-hw-platform and the names that ask it: x86, aarch64, or aarch64 and a family. It runs as root too, in mkinitcpio and the
// installer's chroot, and then the environment picks nothing: only the live paths count. The script's comments tell why each rule is.
#include "facts.hpp"
#include <entropy/text.hpp>
#include <sys/utsname.h>

using namespace entropy;

namespace facts {
namespace {

struct Roots {
    std::string proc = "/proc", sys = "/sys", image, image_dir = "/var/lib/entropy/image";
    std::vector<std::string> trees{"/proc/device-tree/compatible", "/sys/firmware/devicetree/base/compatible"};
    uid_t owner = 0;
    bool root = false;
};

Roots roots() {
    Roots at;
    at.root = !::geteuid();
    if (at.root) return at;
    const std::string proc = environment("ENTROPY_PROC_ROOT"), sys = environment("ENTROPY_SYS_ROOT"), image = environment("ENTROPY_IMAGE_ROOT");
    if ((proc + sys + image).empty()) return at;
    at.proc = proc;
    at.sys = sys;
    at.image = image;
    at.image_dir = image.empty() ? "" : image + "/var/lib/entropy/image";
    at.owner = ::geteuid();
    at.trees.clear();
    if (!proc.empty()) at.trees.push_back(proc + "/device-tree/compatible");
    if (!sys.empty()) at.trees.push_back(sys + "/firmware/devicetree/base/compatible");
    return at;
}

bool booted(const Roots &at) {
    if (!is_folder(at.image + "/run/systemd/system")) return false;
    if (!at.proc.empty() && there(at.proc + "/1/root")) {
        const auto one = status(at.proc + "/1/root"), here = status(at.image + "/");
        if (!one || !here || one->st_dev != here->st_dev || one->st_ino != here->st_ino) return false;
    }
    if (!at.proc.empty() && may(at.proc + "/1/comm", R_OK)) {
        const std::string comm = text_of(at.proc + "/1/comm", 4096);
        if (first_line(comm) != "systemd" || !comm.contains('\n')) return false;
    }
    return true;
}

bool trusted(const std::string &path, uid_t owner) {
    const auto found = status(path, false);
    return found && !S_ISLNK(found->st_mode) && found->st_uid == owner && !(found->st_mode & 022U);
}

bool known(std::string_view platform) {
    constexpr auto all = std::to_array<std::string_view>({"x86", "aarch64", "aarch64-apple", "aarch64-qualcomm", "aarch64-n1x", "aarch64-gb10"});
    return std::ranges::contains(all, platform);
}

Reply failed_with(const std::string &why) {
    note(why);
    return {1, {}};
}
Reply contradiction(const std::string &why) { return failed_with("Error: contradictory platform identity: " + why); }

Reply from_manifest(const Roots &at, const std::string &manifest, const std::string &cpu) {
    if (!is_folder(at.image_dir) || !is_file(manifest) || !trusted(at.image_dir, at.owner) || !trusted(manifest, at.owner))
        return failed_with("Error: the image manifest " + manifest + " is not a root-owned regular file");
    const std::string text = text_of(manifest, text_limit);
    std::string format, platform;
    for (std::string_view one : lines(text)) {
        if (one.empty() || one.starts_with('#')) continue;
        const std::size_t equals = one.find('=');
        if (equals == std::string_view::npos) return failed_with("Error: the image manifest " + manifest + " is malformed: " + std::string(one));
        const std::string_view key = one.substr(0, equals), value = one.substr(equals + 1);
        if (key == "format") format = value;
        if (key == "platform") platform = value;
    }
    if (format != "1") return failed_with("Error: the image manifest " + manifest + " is not format=1");
    // What image builders wrote before the names settled.
    if (platform == "apple-silicon") platform = "aarch64-apple";
    else if (platform == "generic-aarch64") platform = "aarch64";
    else if (platform == "generic") platform = "x86";
    else if (platform == "qualcomm") platform = "aarch64-qualcomm";
    if (!known(platform)) return failed_with("Error: the image manifest " + manifest + " names no known platform: " + (platform.empty() ? "none" : platform));
    if ((platform == "x86") == (cpu == "aarch64")) return contradiction(manifest + " names " + platform + " hardware but the CPU is " + cpu);
    return line(platform);
}

Reply detect() {
    const Roots at = roots();
    std::string cpu;
    if (at.root) {
        utsname found{};
        if (!::uname(&found)) cpu = static_cast<const char *>(found.machine);
    } else cpu = machine();
    if (cpu.empty()) return failed_with("Error: cannot read the CPU architecture");

    const std::string manifest = at.image_dir + "/target";
    if (!at.image_dir.empty() && (there(manifest) || is_link(manifest)) && !booted(at)) return from_manifest(at, manifest, cpu);

    std::string vendor, vendor_source;
    for (const auto &source : at.trees) {
        if (!may(source, R_OK)) continue;
        const std::string text = text_of(source, text_limit);
        bool apple = false, qcom = false;
        for (std::string_view rest = text; !rest.empty();) {
            const std::size_t end = rest.find('\0');
            apple = apple || rest.substr(0, end).starts_with("apple,");
            qcom = qcom || rest.substr(0, end).starts_with("qcom,");
            rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        }
        if (apple && qcom) return contradiction(source + " names both Apple and Qualcomm hardware");
        const std::string found = apple ? "apple" : qcom ? "qcom" : "none";
        if (!vendor.empty() && vendor != found) return contradiction(vendor_source + " says " + vendor + " but " + source + " says " + found);
        vendor = found;
        vendor_source = source;
    }

    std::string n1x, gb10;
    if (!at.sys.empty()) {
        for (const auto &device : glob(at.sys + "/bus/acpi/devices/NVDA0200:*"))
            if (is_folder(device)) { n1x = device; break; }
        for (const auto &device : glob(at.sys + "/bus/pci/devices/*")) {
            auto first = [&](const char *name) { const std::string text = text_of(device + name, 4096); return std::string(first_line(text)); };
            if (first("/vendor") != "0x10de") continue;
            const std::string id = first("/device");
            if (n1x.empty() && (id == "0x2e03" || id == "0x2e06")) n1x = device;
            else if (gb10.empty() && id == "0x2e12") gb10 = device;
            if (!n1x.empty() && !gb10.empty()) break;
        }
    }
    if (!n1x.empty() && !gb10.empty()) return contradiction(n1x + " is an NVIDIA N1x but " + gb10 + " is an NVIDIA GB10");
    const bool other = vendor == "apple" || vendor == "qcom";
    for (const auto &[source, what, platform] : {std::tuple{n1x, "an NVIDIA N1x", "aarch64-n1x"}, std::tuple{gb10, "an NVIDIA GB10", "aarch64-gb10"}}) {
        if (source.empty()) continue;
        if (other) return contradiction(vendor_source + " names " + vendor + " hardware but " + source + " is " + what);
        if (cpu != "aarch64") return contradiction(source + " is " + what + " but the CPU is " + cpu);
        return line(platform);
    }
    if (!other) return line(cpu == "aarch64" ? "aarch64" : "x86");
    if (cpu != "aarch64") return contradiction(vendor_source + " names " + vendor + " hardware but the CPU is " + cpu);
    if (vendor == "apple") return line("aarch64-apple");
    // A Snapdragon without UEFI is a phone or a Chromebook: plain ARM.
    return line(at.sys.empty() || is_folder(at.sys + "/firmware/efi") ? "aarch64-qualcomm" : "aarch64");
}

Reply is_platform(std::string_view wanted) {
    if (machine() != "aarch64") return yes(false);
    const Reply found = beside("hw-platform", hw_platform);
    return yes(!found.code && found.out == std::string(wanted) + "\n");
}

}

Reply hw_platform(Words) { return detect(); }
Reply hw_apple(Words) { return is_platform("aarch64-apple"); }
Reply hw_apple_silicon(Words) { return beside("hw-aarch64-apple", hw_apple); }
Reply hw_gb10(Words) { return is_platform("aarch64-gb10"); }
Reply hw_n1x(Words) { return is_platform("aarch64-n1x"); }
Reply hw_qualcomm(Words) { return is_platform("aarch64-qualcomm"); }

}
