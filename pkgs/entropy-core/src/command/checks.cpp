// Author: etonedemid
// What needs attention, without a password and at once: the quick checks of entropy/doctor.py. The slow ones are in src/reverse/doctor.cpp.
#include "status.hpp"
#include <linux/magic.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <sys/vfs.h>

namespace command {
namespace {

constexpr double GIB = 1U << 30U;
using Found = std::vector<Finding>;

void restart(Found &out) {
    if (exists("/run/entropy/next-system") && base("system"))
        out.push_back({"warn", "the next start uses another system than the one running", "restart to use it, or   entropy reverse undo   to stay here"});
    if (exists("/etc/tmpfiles.d/entropy-bridge.conf"))
        out.push_back({"warn", "the new desktop is installed and the one from before still runs", "restart the computer"});
    const std::string line = text_of("/proc/cmdline", 1U << 16U);
    constexpr std::string_view name = "entropy.rewind=";
    for (std::size_t at = 0; (at = line.find(name, at)) != line.npos; at += name.size()) {
        const std::string_view rest = std::string_view(line).substr(at + name.size());
        const std::size_t digits = std::min(rest.find_first_not_of("0123456789"), rest.size());
        if ((at && is_word(line[at - 1])) || !digits) continue;
        out.push_back({"warn", "this is a copy of checkpoint system:" + std::string(rest.substr(0, digits)) + ", started by Entropy Rewind. What you change in the system goes with it; your files are the usual ones",
                       "entropy reverse system   makes it stay; a restart leaves it"});
        break;
    }
}

void services(Found &out, const std::string &units, bool here) {
    if (!is_plain(units)) hand_over();
    for (std::string_view line : lines(units)) {
        const auto parts = words(line);
        if (parts.empty()) continue;
        const std::string unit(parts.front());
        if (!is_ascii(unit)) hand_over();
        out.push_back({"bad", unit + " failed", std::string(here ? "journalctl --user -b -u " : "journalctl -b -u ") + unit + "   says why; " +
                       (here ? "systemctl --user restart " : "sudo systemctl restart ") + unit});
    }
}

// os.path.ismount
bool is_mount(const std::string &path) {
    auto own = status(path, false);
    if (!own || S_ISLNK(own->st_mode)) return false;
    auto above = status(path + "/..", false);
    return above && (above->st_dev != own->st_dev || above->st_ino == own->st_ino);
}

void space(Found &out) {
    std::vector<std::pair<unsigned long, unsigned long>> seen;
    for (const std::string path : {"/", "/home", "/boot", "/efi", "/nix"}) {
        if (path != "/" && !is_mount(path)) continue;
        struct statvfs s{};
        if (::statvfs(path.c_str(), &s) || !status(path)) continue;
        // Subvolumes of one disk report the same numbers.
        if (!s.f_blocks || std::ranges::find(seen, std::pair(s.f_blocks, s.f_bfree)) != seen.end()) continue;
        seen.emplace_back(s.f_blocks, s.f_bfree);
        const double free = static_cast<double>(s.f_bavail) * static_cast<double>(s.f_frsize), share = static_cast<double>(s.f_bavail) / static_cast<double>(s.f_blocks);
        const bool small = static_cast<double>(s.f_blocks) * static_cast<double>(s.f_frsize) < 8 * GIB;
        if (small ? free >= 100 * 1048576.0 : free >= 10 * GIB && share >= 0.03) continue;
        out.push_back({free < (small ? 30 * 1048576.0 : 3 * GIB) ? "bad" : "warn", path + " has only " + size_of(free) + " free",
                       small ? "sudo entropy-uki build   removes what is left over there"
                             : "entropy reverse prune   and   sudo pacman -Sc   free some; filelight shows what is large"});
    }
}

bool nvidia_card() {
    const std::string at = "/sys/bus/pci/devices/";
    return std::ranges::any_of(entries(at), [&](const Entry &e) {
        const std::string vendor = text_of(at + e.name + "/vendor", 4096);
        return trim(vendor) == "0x10de" && text_of(at + e.name + "/class", 4096).starts_with("0x03");
    });
}
// The driver's version in the name of its library, "" for another file.
std::string_view driver_in(std::string_view file) {
    constexpr std::string_view start = "libnvidia-ml.so.";
    if (!file.starts_with(start)) return {};
    file.remove_prefix(start.size());
    const std::size_t point = file.find_first_not_of("0123456789");
    return point && point != file.npos && file[point] == '.' && file.size() > point + 1 && file.find_first_not_of("0123456789.") == file.npos ? file : std::string_view();
}

void driver(Found &out) {
    utsname name{};
    if (::uname(&name)) hand_over();
    const std::string kernel(static_cast<const char *>(name.release));
    const bool modules = is_folder("/usr/lib/modules/" + kernel);
    if (!modules) out.push_back({"warn", "the running kernel " + kernel + " was replaced by an update, so new hardware may not be recognized", "restart the computer"});
    const std::string text = text_of("/sys/module/nvidia/version", 4096), loaded(trim(text));
    // The usual case needs no list of the thousands of libraries.
    const std::string own = "libnvidia-ml.so." + loaded;
    if (!loaded.empty() && !driver_in(own).empty() && status("/usr/lib/" + own, false)) return;
    std::string first;
    for (const Entry &e : entries("/usr/lib"))
        if (first.empty()) first = driver_in(e.name);
    if (first.empty()) return;
    if (!loaded.empty()) out.push_back({"bad", "the NVIDIA driver on the disk is " + first + " and the running one is " + loaded + ", so new programs cannot use the card", "restart the computer"});
    else if (modules && nvidia_card())
        out.push_back({"bad", "the NVIDIA module is not loaded although there is a card", "sudo modprobe nvidia   says why; entropy reverse system   goes back to a system where it worked"});
}

void packages(Found &out) {
    if (exists("/var/lib/pacman/db.lck")) hand_over();          // somebody is at it, or stopped halfway
    if (auto last = updated(); last && *last && now() - static_cast<double>(*last) > 45 * 86400.0) out.push_back({"warn", "the last update was " + ago(*last), "entropy update"});
}

// Settings files a package brought but did not put in place. A folder that may not be read is passed over.
void find_new(const Fd &folder, const std::string &path, int depth, std::vector<std::string> &found) {
    auto inside = entries(folder);
    if (!inside || depth > 40) hand_over();
    for (const auto &[name, type] : *inside) {
        if (type == DT_DIR) {
            if (auto below = open_folder(name, folder.get(), false)) find_new(*below, path + "/" + name, depth + 1, found);
        } else if (name.ends_with(".pacnew") && !(type == DT_LNK && is_folder(path + "/" + name))) found.push_back(path + "/" + name);
    }
}
void configs(Found &out) {
    std::vector<std::string> found;
    if (auto etc = open_folder("/etc")) find_new(*etc, "/etc", 0, found);
    if (found.empty()) return;
    if (!std::ranges::all_of(found, is_text)) hand_over();
    std::ranges::sort(found);
    const bool more = found.size() > 4;
    const std::string number = count_of(found.size(), "settings file has a newer version", "settings files have newer versions");
    if (more) found.resize(4);
    out.push_back({"warn", number + " beside yours: " + joined(found, ", ") + (more ? " and more" : ""), "sudo DIFFPROG=meld pacdiff   compares them one by one"});
}

void checkpoints(Found &out, const std::string &timer) {
    for (auto [scope, what, path] : {std::tuple("home", "your home", "/home"), std::tuple("system", "the system", "/")}) {
        if (!base(scope).value_or("").empty() || (std::string_view(scope) == "home" && !is_mount(path))) continue;
        if (stand_in("stat")) hand_over();
        struct statfs s{};
        const bool fine = !::statfs(path, &s) && s.f_type == BTRFS_SUPER_MAGIC;
        out.push_back({"bad", std::string("there are no checkpoints of ") + what, fine ? "sudo systemctl restart entropy-checkpoints" : std::string(path) + " is not on btrfs: only a new installation changes that"});
    }
    if (base("home").value_or("").empty() && base("system").value_or("").empty()) return;
    const std::size_t over = excess(every()).size();
    const Limits lim = limits();
    const long held = used();
    if (static_cast<double>(held) > static_cast<double>(lim.home_gib) * GIB * 1.1)
        out.push_back({"warn", "checkpoints hold " + size_of(static_cast<double>(held)) + ", more than the " + std::to_string(lim.home_gib) + " GB you allow", "sudo entropy reverse prune   or a higher HOME_GIB in /etc/entropy/checkpoints.conf"});
    else if (over > 15) out.push_back({"warn", std::to_string(over) + " checkpoints are past their time and still here", "sudo entropy reverse prune"});
    if (trim(timer) != "active") out.push_back({"warn", "nothing deletes old checkpoints", "sudo systemctl enable --now entropy-prune.timer"});
}

std::vector<std::string> failed_units(bool here) {
    std::vector<std::string> out{tool("systemctl")};
    if (here) out.emplace_back("--user");
    for (auto word : {"list-units", "--state=failed", "--plain", "--no-legend", "--no-pager"}) out.emplace_back(word);
    return out;
}

}

std::optional<long> updated() {
    auto s = status("/var/lib/pacman/local");
    if (!s) return std::nullopt;
    return static_cast<long>(static_cast<double>(s->st_mtim.tv_sec) + 1e-9 * static_cast<double>(s->st_mtim.tv_nsec));
}

Checks::Checks() : failed(failed_units(false)), prune({tool("systemctl"), "is-active", "entropy-prune.timer"}) {
    if (::geteuid() != 0 && !variable("XDG_RUNTIME_DIR").value_or("").empty()) failed_here.emplace(failed_units(true));
}

std::vector<Checked> Checks::each() {
    std::vector<Checked> all{{"Restart", {}}, {"Services", {}}, {"Space", {}}, {"Kernel and driver", {}}, {"Packages", {}}, {"Settings files", {}}, {"Checkpoints", {}}};
    auto part = [&](std::size_t i) -> Found & { return all.at(i).findings; };
    restart(part(0));
    // Everything that reads files comes while the others are still at work.
    space(part(2));
    driver(part(3));
    packages(part(4));
    configs(part(5));
    (void)every();
    services(part(1), failed.heard().value_or(Answer{}).text, false);
    if (failed_here) services(part(1), failed_here->heard().value_or(Answer{}).text, true);
    checkpoints(part(6), prune.hear().text);
    return all;
}
Found Checks::look() {
    Found out;
    for (Checked &one : each()) std::ranges::move(one.findings, std::back_inserter(out));
    return out;
}

}
