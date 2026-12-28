// Author: etonedemid
// One program for Entropy's network and Bluetooth commands (docs/net.md). The name it is called by says which.
#include "common.hpp"
#include <algorithm>
#include <array>
#include <clocale>
#include <csignal>

using namespace entropy;
using namespace entropy::net;

namespace {
struct Named {
    std::string_view name;      // without "entropy-"
    int (*run)(const Words &);
};
constexpr std::array<Named, 19> commands{{{"network-status", status}, {"network-band", band}, {"network-password", password}, {"network-qr", qr},
                                           {"network-signal", signal_list}, {"network-wifi", wifi}, {"bluetooth", bluetooth}, {"bluetooth-power", bluetooth_power},
                                           {"dns", dns}, {"network-captive-dns", captive_dns}, {"network-captive-portal", captive_portal},
                                           {"network-speedtest", speedtest}, {"network-wifi-powersave", wifi_powersave},
                                           {"restart-wifi", restart_wifi}, {"restart-bluetooth", restart_bluetooth}, {"bluetooth-device", bluetooth_device},
                                           {"disk-speedtest", disk_speedtest}, {"tailscale-send", tailscale_send}, {"tailscale-receive", tailscale_receive}}};
const Named *named(std::string_view name) {
    if (name.starts_with("entropy-")) name.remove_prefix(8);
    const auto found = std::ranges::find(commands, name, &Named::name);
    return found == commands.end() ? nullptr : std::to_address(found);
}

constexpr std::string_view help = R"(entropy-net - network and Bluetooth

  entropy-net WORD [WORDS...]      the same as entropy-WORD
  entropy-net --list               every word there is
)";

int main_of(Words words) {
    // By the script's name (the kernel puts it after the interpreter), by a link's name, or by the word.
    const std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    if (const Named *command = named(called)) return command->run(words);
    std::string word = words.empty() ? "--help" : words.front();
    if (!words.empty()) words.erase(words.begin());
    if (word.contains('/')) {
        // A link under any name: the file that it leads to has ours.
        if (!named(base_name(word)) && is_link(word)) word = real_path(word);
        word = std::string(base_name(word));
    } else if (!words.empty() && words.front() == "--help") word = "--help";        // a question is never the deed
    if (const Named *command = named(word)) return command->run(words);
    if (word == "--help" || word == "-h" || word == "help") return out(help), 0;
    if (word == "--list") {
        for (const Named &c : commands) line(c.name);
        return 0;
    }
    return complain("entropy-net: there is no \"" + plain(word) + "\"; entropy-net --list says what there is", 2);
}

}

int main(int argc, char **argv) {
    // Started without one of these three, the bus would get its number, and what we print with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)Fd(open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    pipe_before = std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);      // ignored by who started us, it would take away the exit codes of what we start
    std::setlocale(LC_CTYPE, "C.UTF-8");
    try {
        const int code = main_of(Words(argv, std::next(argv, argc)));
        if (output()) return code;
        if (output().error().code != EPIPE) complain(output().error().text);
        return code ? code : 1;
    } catch (const std::exception &e) {
        return complain("entropy-net: " + std::string(e.what()));
    }
}
