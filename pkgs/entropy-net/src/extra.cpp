// Author: etonedemid
// The small ones: the speed test's launcher (the test itself is speed/main.cpp), Wi-Fi's power saving, the two restarts and one Bluetooth device.
#include "shared.hpp"
#include "tool.hpp"
#include <entropy/lock.hpp>

namespace entropy::net {
namespace {

bool root() { return ::geteuid() == 0; }
// A path that a test may move. Root keeps the real one.
std::string place(const char *variable, std::string real) {
    const std::string given = root() ? std::string() : environment(variable);
    return given.empty() ? real : given;
}
std::vector<std::string> wireless_devices(const std::string &net) {
    std::vector<std::string> all;
    for (const Entry &e : entries(net, 1000))
        if (!e.name.starts_with('.') && is_folder(net + "/" + e.name + "/wireless")) all.push_back(e.name);
    std::ranges::sort(all);
    return all;
}
bool scan_name(std::string_view name) {
    const auto plain_letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
    return !name.empty() && name.size() <= 15 && plain_letter(name.front()) && std::ranges::all_of(name, [&](char c) { return plain_letter(c) || c == '.' || c == '-'; });
}

// -- power saving

struct Powersave {
    std::string mode, net = place("ENTROPY_NET_PATH", "/sys/class/net");
    std::string power = place("ENTROPY_POWER_SUPPLY_PATH", "/sys/class/power_supply"), modules = place("ENTROPY_SYS_MODULE_PATH", "/sys/module");

    std::string desired() const {
        bool battery = false, mains = false;
        for (const Entry &e : entries(power, 1000)) {
            const std::string at = power + "/" + e.name;
            const auto type = small_file(at + "/type");
            if (!type || e.name.starts_with('.') || small_file(at + "/scope").value_or("") == "Device") continue;
            if (*type == "Battery") battery = true;
            else if ((*type == "Mains" || type->starts_with("USB")) && small_file(at + "/online") == "1") mains = true;
        }
        return !battery || mains ? "off" : "on";
    }
    // Only a saved connection that leaves power saving at its default is ours to change.
    static bool profile_allows(const std::string &iface) {
        const std::string uuid = said({"nmcli", "-g", "GENERAL.CON-UUID", "dev", "show", iface});
        if (uuid.empty() || uuid == "--") return true;
        int code = 0;
        const std::string set = said({"nmcli", "-g", "802-11-wireless.powersave", "con", "show", "uuid", uuid}, 10s, &code);
        return !code && (set.empty() || set == "0" || set.starts_with("0 ") || set == "default");
    }
    bool no_eht(const std::string &iface) const {
        const auto phy = small_file(net + "/" + iface + "/phy80211/name");
        if (!phy) return false;
        int code = 0;
        const std::string info = said({"iw", "phy", *phy, "info"}, 10s, &code);
        return !code && !info.contains("EHT");
    }
    // The radios seen to save power without losing the link or answering late. Wi-Fi 7 of Intel and Qualcomm, which freezes or stops
    // sending, and what was not measured stay off.
    bool verified(const std::string &iface) const {
        const std::string device = net + "/" + iface + "/device";
        const auto vendor = small_file(device + "/vendor"), id = small_file(device + "/device");
        if (!vendor || !id || !is_link(device + "/driver")) return false;
        const std::string link = real_path(device + "/driver"), driver(base_name(link));
        const std::string maker = lower_all(*vendor), model = lower_all(*id);
        if (driver == "iwlwifi" && maker == "0x8086") {
            static constexpr std::array<std::string_view, 13> wifi6{"0x2723", "0x2725", "0x02f0", "0x06f0", "0x34f0", "0x43f0", "0xa0f0", "0x51f0", "0x51f1", "0x54f0", "0x7a70", "0x7af0", "0x7e40"};
            if (std::ranges::find(wifi6, model) != wifi6.end()) return true;
            if (model == "0x7740") return !is_folder(modules + "/iwlmld") && no_eht(iface);
            return false;
        }
        return maker == "0x17cb" && model == "0x1103" && driver == "ath11k_pci";
    }
    void apply(const std::string &iface, std::string target) const {
        if (!is_folder(net + "/" + iface + "/wireless")) return;
        if (mode == "auto" && !profile_allows(iface)) return;
        if (target == "on" && !verified(iface)) {
            if (mode != "auto") return;
            target = "off";
        }
        (void)code_of({"iw", "dev", iface, "set", "power_save", target});
    }
};

// Standard output and error go nowhere while this lives.
class Mute {
    Fd had_out, had_err;
public:
    Mute() : had_out(::fcntl(1, F_DUPFD_CLOEXEC, 3)), had_err(::fcntl(2, F_DUPFD_CLOEXEC, 3)) {
        const Fd nowhere(open_raw(AT_FDCWD, "/dev/null", O_WRONLY));
        if (nowhere && had_out && had_err) ::dup2(nowhere.get(), 1), ::dup2(nowhere.get(), 2);
    }
    ~Mute() {
        if (had_out) ::dup2(had_out.get(), 1);
        if (had_err) ::dup2(had_err.get(), 2);
    }
    Mute(const Mute &) = delete;
    Mute &operator=(const Mute &) = delete;
};

}

int speedtest(const Words &args) {
    std::string client = environment("ENTROPY_SPEEDTEST_BINARY");
    if (client.empty()) client = "/usr/lib/entropy/entropy-speedtest";
    if (args.size() != 1 || (args.front() != "down" && args.front() != "up")) return complain("Usage: entropy-network-speedtest [down|up]", 2);
    if (::access(client.c_str(), X_OK)) return complain("The speed test client is missing");
    // A scan that the network panel started can run for longer than the test and takes the radio off its channel.
    const std::string net = place("ENTROPY_NET_PATH", "/sys/class/net"), iw = place("ENTROPY_IW_BINARY", "/usr/bin/iw");
    if (!::access(iw.c_str(), X_OK))
        for (const std::string &iface : wireless_devices(net)) {
            if (small_file(net + "/" + iface + "/operstate") != "up" || !scan_name(iface)) continue;
            if (root()) (void)code_of({iw, "dev", iface, "scan", "abort"});
            else (void)code_of({"sudo", "-n", iw, "dev", iface, "scan", "abort"});
        }
    // The client takes our place, so that stopping it stops the transfers, and it sees who started us.
    ::setenv("ENTROPY_SPEEDTEST_PARENT_PID", std::to_string(::getppid()).c_str(), 1);
    std::vector<std::string> words{client, args.front()};
    auto argv = detail::pointers(words);
    std::signal(SIGPIPE, pipe_before);
    ::execv(client.c_str(), argv.data());
    return complain("entropy-network-speedtest: cannot start " + client, 126);
}

int wifi_powersave(const Words &args) {
    if (root()) ::setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/bin:/usr/sbin:/bin:/sbin", 1);
    const std::string mode = args.empty() || args.front().empty() ? "auto" : args.front(), only = args.size() > 1 ? args.at(1) : "";
    if (args.size() > 2 || (mode != "auto" && mode != "on" && mode != "off") || only.contains('/') || only == "." || only == "..")
        return complain("Usage: entropy-network-wifi-powersave [auto|on|off] [iface]");
    // udev and NetworkManager may both call at once, and the earlier one must not write over the newer state.
    const std::string lock_file = root() ? "/run/entropy-wifi-powersave.lock" : environment("ENTROPY_WIFI_POWERSAVE_LOCK");
    std::optional<Lock> held;
    if (!lock_file.empty()) {
        const mode_t before = ::umask(077);      // whoever can open the lock can hold it
        auto taken = Lock::take(lock_file, Deadline(120s));
        ::umask(before);
        if (!taken) return complain("entropy-network-wifi-powersave: " + taken.error().text);
        held.emplace(std::move(*taken));
    }
    const Powersave save{mode};
    const std::string target = mode == "auto" ? save.desired() : mode;
    if (!only.empty()) save.apply(only, target);
    else
        for (const std::string &iface : wireless_devices(save.net)) save.apply(iface, target);
    return 0;
}

int restart_wifi(const Words &) {
    out("Unblocking wifi...\n\n");
    (void)through({"rfkill", "unblock", "wifi"});
    (void)through({"nmcli", "networking", "on"});
    (void)through({"nmcli", "radio", "wifi", "on"});
    (void)code_of({"nmcli", "device", "wifi", "rescan"});
    if (const int code = through({"rfkill", "list", "wifi"})) return code;
    int code = 0;
    const std::string hard = said({"rfkill", "--raw", "--noheadings", "--output", "HARD", "list", "wifi"}, 10s, &code, {"LC_ALL=C"});
    if (code) return code;
    const auto rows = lines_of(hard);
    if (std::ranges::find(rows, "blocked") != rows.end()) return complain("Wi-Fi is still hardware-blocked; software unblock cannot clear this state.");
    return 0;
}

int restart_bluetooth(const Words &) {
    out("Unblocking bluetooth...\n\n");
    (void)through({"rfkill", "unblock", "bluetooth"});
    return through({"rfkill", "list", "bluetooth"});
}

int bluetooth_device(const Words &args) {
    const std::string action = args.empty() ? "" : args.at(0), address = args.size() > 1 ? args.at(1) : "";
    bool right = address.size() == 17;
    for (std::size_t i = 0; right && i < address.size(); ++i)
        right = i % 3 == 2 ? address.at(i) == ':' : std::string_view("0123456789abcdefABCDEF").contains(address.at(i));
    if (!right || (action != "pair" && action != "connect" && action != "disconnect" && action != "forget"))
        return complain("Usage: entropy-bluetooth-device [pair|connect|disconnect|forget] <address>");
    // Every step is tried and none is reported, as the script had it. The work is that of entropy-bluetooth.
    const Mute quiet;
    const auto step = [&](const std::string &what) { (void)bluetooth({what, address}); };
    if (action != "disconnect" && bluetooth_power({"is-on"}) != 0) (void)bluetooth_power({"on"});
    // "pair" trusts and connects too: the two steps after it are for a pairing that did not go.
    if (action == "pair") {
        if (bluetooth({"pair", address}) != 0) step("trust"), step("connect");
    }
    else if (action == "connect") step("trust"), step("connect");
    else step(action);
    return 0;
}

}
