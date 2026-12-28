// Author: etonedemid
// The night light: hyprsunset, which tints the screen and answers on a socket of its own beside Hyprland's.
#include "keys.hpp"
#include "pass.hpp"
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>
#include <thread>

using namespace entropy;

namespace keys {
namespace {

using List = std::vector<std::string>;
using std::chrono::milliseconds;

constexpr long on = 4000, off = 6500, neutral = 6000;

// One line, and one read of what comes back: hyprsunset keeps the socket open, so nobody waits for its end.
std::string ask(std::string_view request, const Deadline &deadline) {
    std::string folder = hyprland_folder();
    if (folder.empty()) return {};
    auto fd = connect_unix(folder + "/.hyprsunset.sock", deadline);
    if (!fd || !say(*fd, request, deadline) || !ready(*fd, POLLIN, deadline)) return {};
    std::array<char, 512> buffer;
    ssize_t n = ::recv(fd->get(), buffer.data(), buffer.size(), 0);
    return n > 0 ? std::string(buffer.data(), static_cast<std::size_t>(n)) : std::string();
}
// The first number in what it says.
std::optional<long> temperature() {
    const std::string said = ask("temperature", Deadline(milliseconds(1000)));
    std::size_t begin = said.find_first_of("0123456789");
    if (begin == std::string::npos) return std::nullopt;
    std::string_view digits = std::string_view(said).substr(begin);
    return number<long>(digits.substr(0, digits.find_first_not_of("0123456789")));
}

// The ones that run as this user, or everybody's.
std::vector<pid_t> running(bool mine) {
    std::vector<pid_t> out;
    auto folder = open_folder("/proc");
    if (!folder) return out;
    const auto all = entries(*folder).value_or(std::vector<Entry>());
    for (const auto &[name, type] : all) {
        auto pid = is_digit(name.front()) ? number<pid_t>(name) : std::nullopt;
        if (!pid) continue;
        if (read_file(name + "/comm", 64, folder->get()).value_or(std::string()) != "hyprsunset\n") continue;
        auto owner = status_at(folder->get(), name);
        if (!mine || (owner && owner->st_uid == ::geteuid())) out.push_back(*pid);
    }
    return out;
}

// It answers some milliseconds after its start. The clock ends the wait: one that hangs would make each try last.
void send(long wanted) {
    Deadline deadline(milliseconds(1000));
    for (;;) {
        (void)ask("temperature " + std::to_string(wanted), Deadline(milliseconds(1000)));
        if (temperature() == wanted || deadline.over()) return;
        std::this_thread::sleep_for(milliseconds(5));
    }
}

}

int night_runs(Words) { return running(true).empty() ? 1 : 0; }

int restart_night(Words) {
    for (pid_t one : running(false)) (void)::kill(one, SIGTERM);
    (void)start_apart(List{"uwsm-app", "--", "hyprsunset"});
    return 0;
}

int toggle_night(Words words) {
    constexpr std::string_view usage = "Usage: entropy-toggle-nightlight [--on|--off|--status]";
    std::string wish = words.empty() ? "" : words.front();
    if (words.size() == 1 && (wish == "-h" || wish == "--help")) { print_line(std::string(usage)); return 0; }
    if (words.size() > 1 || (!wish.empty() && wish != "--on" && wish != "--off" && wish != "--status")) { note(usage); return 1; }
    if (hyprland_folder().empty()) return become_script("toggle-nightlight", words);
    if (wish == "--status") {
        auto now = temperature();
        print_line(std::string("{\"enabled\":") + (now && *now < neutral ? "true" : "false") + ",\"temperature\":" + (now ? std::to_string(*now) : "null") + "}");
        return 0;
    }
    {
        // One change at a time: a second press while the first still waits for hyprsunset would start another one.
        auto lock = Lock::take(lock_folder() + "/entropy-nightlight-" + std::to_string(::getuid()) + ".lock", Deadline(std::chrono::seconds(3)));
        // Decide first, start second: one that was just started already says 4000. Whoever answers runs, and is not looked for.
        auto now = temperature();
        bool runs = now || !running(true).empty();
        bool night = wish.empty() ? !(now && *now < neutral) : wish == "--on";
        if (runs) send(night ? on : off);
        else if (night) {
            // -t wins over the profile that hyprsunset.conf has for this hour; later profiles still take over at their time.
            (void)start_apart(List{"uwsm-app", "--", "hyprsunset", "-t", std::to_string(on)});
            send(on);
        }
        // Even 6500K tints the screen: off also takes the tint away. hyprsunset goes on saying 6500, which --status reads as off.
        if (runs && !night) (void)ask("identity", Deadline(milliseconds(1000)));
    }
    tell_shell({"nightlight", "refresh"});
    return 0;
}

}
