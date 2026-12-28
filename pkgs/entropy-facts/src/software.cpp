// Author: etonedemid
// Versions, regions, hibernation and what else only looks.
#include "facts.hpp"
#include <entropy/hypr.hpp>
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <clocale>
#include <cstring>

using namespace entropy;

namespace facts {
namespace {

std::string desktop_folder() {
    std::string path = or_else("ENTROPY_PATH", "/usr/share/entropy/desktop");
    if (path.ends_with('/')) path.pop_back();
    return path;
}

std::optional<std::string> git_short(const std::string &folder) {
    const Said said = ask({"git", "-C", folder, "rev-parse", "--short", "HEAD"});
    return said.text.empty() ? std::nullopt : std::optional(said.text);
}

std::string region_name() {
    const std::string file = or_else("ENTROPY_REGION_FILE", "/etc/entropy/region");
    const std::string region = is_file(file) ? text_in(file).value_or("") : "";
    return region.empty() ? "global" : region;
}

// The last line of the log that says "upgraded": the log grows for years, so from its end.
std::string last_upgrade(const std::string &log) {
    auto fd = open_file(log);
    if (!fd) { note("grep: " + log + ": " + std::generic_category().message(fd.error().code)); return {}; }
    const auto size = status(fd->get());
    for (off_t window = 1 << 16; size; window *= 4) {
        const off_t from = std::max<off_t>(0, size->st_size - window);
        std::string part(static_cast<std::size_t>(std::min<off_t>(window, size->st_size - from)), '\0');
        const ssize_t got = ::pread(fd->get(), part.data(), part.size(), from);
        if (got < 0) return {};
        part.resize(static_cast<std::size_t>(got));
        std::string_view rest = part;
        if (from) rest.remove_prefix(std::min(rest.size(), rest.find('\n') + 1));   // the first is cut
        std::string found;
        for (std::string_view one : lines(rest))
            if (one.contains("upgraded")) found = one;
        if (!found.empty() || !from || window > (1 << 24)) return found;
    }
    return {};
}

bool git_clone(const std::string &folder) { return !is_link(folder) && is_folder(folder + "/.git"); }
Reply extras(const std::string &what) {
    List found;
    for (const auto &one : each(home() + "/.config/entropy/" + what))
        if (git_clone(one)) found.push_back(one);
    // A shell's "*" is in the order of the person's language.
    std::setlocale(LC_COLLATE, "");
    std::ranges::sort(found, [](const std::string &a, const std::string &b) { return ::strcoll(a.c_str(), b.c_str()) < 0; });
    std::setlocale(LC_COLLATE, "C");        // the menu's patterns are read by it too
    Reply reply = yes(!found.empty());
    for (const auto &one : found) reply.out += one + "\n";
    return reply;
}

bool encrypted(const Json &device) {
    if (device["type"].text == "crypt") return true;
    const Json &below = device["children"];
    return below.type == Json::Array && !below.items.empty() && std::ranges::all_of(below.items, encrypted);
}

std::string field(std::string_view line_of, std::size_t at) {
    const auto parts = words(line_of);
    return at < parts.size() ? std::string(parts.at(at)) : std::string();
}

int quietly(const List &words) { return ask(words, seconds(10)).code; }

}

Reply version(Words) {
    if (const std::string path = desktop_folder(); path != "/usr/share/entropy/desktop") {
        const auto hash = git_short(path);
        return line(hash ? "dev (" + *hash + ")" : "dev");
    }
    if (const auto found = package_version("entropy-desktop")) return line(*found);
    return yes(false);
}

Reply version_pkgs(Words) {
    std::string upgraded = last_upgrade("/var/log/pacman.log");
    if (const std::size_t open = upgraded.find('['); open != std::string::npos) {
        const std::size_t close = upgraded.find(']', open + 1);
        if (close != std::string::npos && close > open + 1) upgraded = upgraded.substr(0, open) + upgraded.substr(open + 1, close - open - 1);
    }
    const std::string locale = ask({"entropy-language", "locale"}, seconds(10), true).text;
    auto date = [&](const char *form, bool translated) {
        Command command{.words = {"date", "-d", upgraded, form}, .answer = true, .complain = true};
        if (translated) command.environment = {"LC_TIME=" + locale};
        auto said = run(command);
        std::string text = said ? said->text : std::string();
        while (text.ends_with('\n')) text.pop_back();
        return text;
    };
    const std::string day = date("+%A %d %B %Y", true), clock = date("+%H:%M", false);
    return passed_on({"entropy-i18n", "about.updatedAt", day, clock});
}

// The CPU row of the About box, in two when it overruns the box's 47 columns.
Reply about_cpu(Words words_given) {
    const auto all = Json::parse(ask({"fastfetch", "--logo", "none", "--pipe", "--structure", "cpu", "--format", "json"}).text);
    if (!all || all->type != Json::Array || all->items.empty()) return {};
    const Json &result = all->items.front()["result"];
    const std::string name = result["cpu"].is_string() ? result["cpu"].text : std::string();
    if (name.empty()) return {};
    std::string cores;
    if (const Json &types = result["coreTypes"]; types.items.size() > 1)
        for (const auto &one : types.items) cores += (cores.empty() ? "" : "+") + one["count"].str();
    else cores = result["cores"]["online"].str();
    const Json &frequency = result["frequency"], &most = frequency["max"].num() > 0 ? frequency["max"] : frequency["base"];
    std::string details = "(" + cores + ")";
    if (const auto mhz = number<long long>(most.text); mhz && *mhz > 0) {
        std::array<char, 400> digits{};     // as "%.2f" rounds, to the last half
        const auto [end, error] = std::to_chars(digits.begin(), digits.end(), static_cast<double>(*mhz) / 1000, std::chars_format::fixed, 2);
        if (error == std::errc()) details += " @ " + std::string(digits.begin(), end) + " GHz";
    }
    const std::string whole = name + " " + details, which = words_given.empty() || words_given.front().empty() ? "name" : words_given.front();
    const auto columns = std::ranges::count_if(whole, [](char c) { return (static_cast<unsigned char>(c) & 0xc0U) != 0x80U; });
    if (columns <= 47) return which == "name" ? line(whole) : yes(false);
    return line(which == "name" ? name : details);
}

Reply region(Words) { return line(region_name()); }
// `[[ $(entropy-region) == NAME ]]`.
Reply region_is(std::string_view name) {
    std::string said = neighbor("region", region).out;
    while (said.ends_with('\n')) said.pop_back();
    return yes(said == name);
}
Reply region_cn(Words) { return region_is("cn"); }
Reply region_global(Words) { return region_is("global"); }

Reply hibernation_available(Words) {
    const std::string power = or_else("ENTROPY_SYS_POWER_PATH", "/sys/power"), swaps = or_else("ENTROPY_SWAPS_PATH", "/proc/swaps");
    const std::string resume = or_else("ENTROPY_RESUME_CONF_PATH", "/etc/mkinitcpio.conf.d/entropy_resume.conf"), swapfile = or_else("ENTROPY_HIBERNATION_SWAP_FILE", "/swap/swapfile");
    if (!may(power + "/state", R_OK) || !may(power + "/image_size", R_OK)) return yes(false);
    // The kernel drops "disk" whenever it will refuse the request.
    if (!(" " + text_in(power + "/state").value_or("") + " ").contains(" disk ")) return yes(false);
    constexpr long long most = 1LL << 50;      // KiB: more than any computer, and 1024 times it still fits
    long long kib = 0;
    bool listed = false;
    const std::string table = text_of(swaps, text_limit);
    for (std::string_view one : lines(table)) {
        if (field(one, 0) == swapfile) listed = true;
        if (one.contains("Filename") || one.contains("zram")) continue;
        const std::string size = field(one, 2);
        kib = std::min(most, kib + std::clamp<long long>(number<long long>(size).value_or(0), 0, most));
    }
    long long bytes = 1024 * kib;
    if (const auto file = status(swapfile, false); !listed && file) bytes += std::clamp<long long>(file->st_size, 0, most);
    const auto image = number<unsigned long long>(text_in(power + "/image_size").value_or(""));
    return yes(image && static_cast<unsigned long long>(bytes) > *image && is_file(resume));
}

Reply hibernation_encrypted(Words) {
    const std::string swapfile = or_else("ENTROPY_HIBERNATION_SWAP_FILE", "/swap/swapfile"), fstab = or_else("ENTROPY_FSTAB_PATH", "/etc/fstab");
    std::string found = ask({"swapon", "--show=NAME", "--noheadings", "--raw"}, seconds(10), true).text + "\n";
    const std::string table = text_of(fstab, text_limit);
    for (std::string_view one : lines(table))
        if (field(one, 0) == swapfile && field(one, 2) == "swap") { found += swapfile + "\n"; break; }
    bool any = false;
    for (std::string_view one : lines(found)) {
        const std::string swap(trim(one));
        if (swap.empty() || swap.starts_with("/dev/zram")) continue;
        any = true;
        std::string device = swap;
        if (is_file(swap)) {
            device = ask({"findmnt", "-no", "SOURCE", "-T", swap}, seconds(10), true).text;
            device = device.substr(0, device.find('['));
        }
        // Every path from the swap down to a disk has to pass through a crypt mapping.
        const auto tree = Json::parse(ask({"lsblk", "-J", "-s", "-p", "-o", "NAME,TYPE", device}).text);
        const Json *devices = tree ? tree->find("blockdevices") : nullptr;
        if (!devices || devices->type != Json::Array || devices->items.empty() || !std::ranges::all_of(devices->items, encrypted)) return yes(false);
    }
    return yes(any);
}

Reply theme_extras(Words) { return extras("themes"); }
Reply icons_extras(Words) { return extras("icons"); }

// The default route runs over Wi-Fi that NetworkManager has activated.
Reply wifi_connected(Words) {
    const Said route = ask({"ip", "route", "get", "1.1.1.1"});
    if (route.code) return yes(false);
    const auto parts = words(route.text);
    const auto at = std::ranges::find(parts, std::string_view("dev"));
    if (at == parts.end() || std::next(at) == parts.end()) return yes(false);
    const std::string device(*std::next(at));
    if (!is_folder(or_else("ENTROPY_NET_CLASS_PATH", "/sys/class/net") + "/" + device + "/wireless")) return yes(false);
    const List manager{"busctl", "--system", "call", "org.freedesktop.NetworkManager", "/org/freedesktop/NetworkManager", "org.freedesktop.NetworkManager", "GetDeviceByIpIface", "s", device};
    const std::string path = ask(manager).text;
    if (!path.starts_with("o \"/") || !path.ends_with('"') || path.size() < 6 || path.find('"', 3) != path.size() - 1) return yes(false);
    const std::string object = path.substr(3, path.size() - 4);
    return yes(ask({"busctl", "--system", "get-property", "org.freedesktop.NetworkManager", object, "org.freedesktop.NetworkManager.Device", "State"}).text == "u 100");
}

// Succeeds when Docker needs sudo.
Reply sudo_docker(Words words_given) {
    const std::string what = words_given.empty() ? "" : words_given.front();
    if (what == "--configured") {
        const std::string user = environment("USER");
        const std::string groups = ask({"id", "-nG", user}).text;
        return yes(!std::ranges::contains(words(groups), std::string_view("docker")));
    }
    if (!what.empty()) { note("Usage: entropy-sudo-docker [--configured]"); return {2, {}}; }
    return yes(!may(or_else("ENTROPY_DOCKER_SOCKET", "/var/run/docker.sock"), W_OK));
}

Reply runs_browser(Words) {
    const std::string found = ask({"pgrep", "-u", environment("USER"), "-x", "chrome|chromium|brave|msedge|firefox"}, seconds(10), true).text;
    std::vector<long> pids;
    for (std::string_view one : lines(found))
        if (const auto pid = number<long>(one)) pids.push_back(*pid);
    if (pids.empty()) return yes(false);
    const std::string clients = systems("hyprctl") ? hyprland_ask("j/clients").value_or("") : ask({"hyprctl", "clients", "-j"}).text;
    const auto all = Json::parse(clients);
    // Windows that cannot be listed: assume some are open.
    if (!all || all->type != Json::Array) return yes(true);
    for (const auto &window : all->items)
        if (const Json *pid = window.find("pid"); pid && std::ranges::contains(pids, pid->integer())) return yes(true);
    return yes(false);
}

Reply runs_dropbox(Words) {
    if (has_command("dropbox-cli") && !quietly({"dropbox-cli", "running"})) return yes(true);
    return {quietly({"pgrep", "-x", "dropbox"}), {}};
}
Reply runs_tailscale(Words) {
    if (has_command("tailscale") && !quietly({"tailscale", "status", "--json"})) return yes(true);
    if (!quietly({"systemctl", "is-active", "--quiet", "tailscaled.service"})) return yes(true);
    return {quietly({"pgrep", "-x", "tailscaled"}), {}};
}

// Only the question is ours. Turning privacy on stays the script's.
Reply bluetooth_privacy(Words words_given) {
    if (words_given.empty() || words_given.front() != "--check") return {become_script("apply-bluetooth-privacy", words_given), {}};
    const std::string conf = "/etc/bluetooth/main.conf";
    if (!is_file(conf)) return yes(false);
    std::string section, current;
    const std::string text = text_of(conf, text_limit);
    for (std::string_view one : lines(text)) {
        if (trim_left(one).starts_with('[')) section = trim(one);
        const std::string_view rest = trim_left(one);
        if (section == "[General]" && rest.starts_with("Privacy") && trim_left(rest.substr(7)).starts_with('=')) current = trim(one.substr(one.find('=') + 1));
    }
    if (current.empty()) return yes(false);
    if (current != "device" || quietly({"systemctl", "is-active", "--quiet", "bluetooth.service"})) return yes(true);
    // Decided, and a daemon that read the file before it was written has not got it yet.
    const std::string shown = ask({"systemctl", "show", "bluetooth.service", "-p", "ActiveEnterTimestamp", "--value", "--timestamp=us+utc"}).text;
    if (shown.empty()) return yes(true);
    auto started = run({.words = {"date", "-d", shown, "+%s%6N"}, .environment = {"LC_ALL=C"}, .answer = true});
    const auto written = status(conf);
    if (!started || started->code || !written) return yes(true);
    const auto began = number<long long>(trim(std::string_view(started->text)));
    return yes(!began || *began >= written->st_mtim.tv_sec * 1000000LL + written->st_mtim.tv_nsec / 1000);
}

Reply high_memory(Words words_given) {
    if (!words_given.empty()) { note("Usage: entropy-apply-high-memory"); return {2, {}}; }
    const std::string meminfo = text_of(or_else("ENTROPY_MEMINFO", "/proc/meminfo"), text_limit);
    std::optional<long long> total;
    for (std::string_view one : lines(meminfo))
        if (field(one, 0) == "MemTotal:") { total = number<long long>(field(one, 1)); break; }
    if (!total || *total < 58720256 || *total > (1LL << 50)) return {};
    const std::string folder = or_else("ENTROPY_USER_RUNTIME_DIR", "/run/systemd/user") + "/app-graphical.slice.d";
    const std::string text = "# >=56 GiB MemTotal (64 GiB+ RAM): reserve 11 GiB outside app-graphical.slice\n"
                             "# so fast desktop app/build bursts stay inside cgroup OOM without capping\n"
                             "# sibling app-models.slice. Override or mask in\n"
                             "# /etc/systemd/user/app-graphical.slice.d/10-entropy-high-memory.conf or\n"
                             "# ~/.config/systemd/user/app-graphical.slice.d/10-entropy-high-memory.conf.\n"
                             "[Slice]\nMemoryMax=" + std::to_string(*total / 1024 - 11264) + "M\n";
    const std::string file = folder + "/10-entropy-high-memory.conf";
    Result<> done = make_folders(folder);
    if (done) done = write_file(file, text);
    if (done && ::chmod(file.c_str(), 0644)) done = failed(errno, "cannot set the mode of", file);
    if (!done) { note(done.error().text); return yes(false); }
    return {};
}

}
