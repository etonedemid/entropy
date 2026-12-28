// Author: etonedemid
// The laptop's lid.
#include "dbus.hpp"
#include "panels.hpp"
#include <entropy/shell.hpp>
#include <thread>

using namespace entropy;

namespace panels {
namespace {

bool closed() {
    const std::string acpi = env_or("ENTROPY_ACPI_LID_PATH", "/proc/acpi/button/lid"), inputs = env_or("ENTROPY_INPUT_CLASS_PATH", "/sys/class/input");
    bool states = false;
    for (const auto &entry : entries(acpi, 64)) {
        const std::string file = acpi + "/" + entry.name + "/state";
        if (entry.name.starts_with('.') || !exists(file)) continue;
        states = true;
        if (text_of(file, 4096).contains("closed")) return true;     // an ACPI lid says it itself
    }
    if (states) return false;
    bool lid = false;
    for (const auto &entry : entries(inputs, 4096)) {
        const std::string text = text_of(inputs + "/" + entry.name + "/capabilities/sw", 4096);
        const auto parts = words(first_line(text));
        if (!entry.name.starts_with('.') && !parts.empty() && std::ranges::all_of(parts.back(), [](char c) { return hex_digit(c) >= 0; }) && (hex_digit(parts.back().back()) & 1)) lid = true;
    }
    if (!lid) return false;
    // Elsewhere only logind reads the switch. This runs in sudo's and polkit's PAM stack: a logind that hangs must not hold them.
    const Deadline deadline(std::chrono::seconds(2));
    auto bus = Bus::system(deadline);
    if (!bus) return false;
    auto state = bus->property("org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "LidClosed", deadline);
    return state && state->type == Json::Bool && state->flag;
}

}

int laptop_closed(Words) { return closed() ? 0 : 1; }

int lid_open(Words) {
    // A switch binding can be replayed while the lid is closed, and logind can lag behind: looked at twice.
    bool shut = closed();
    if (shut) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        shut = closed();
    }
    if (shut) return pass({"entropy-hyprland-monitor-clamshell"});
    // Locked: the lock wakes the screens itself. Not locked, or no shell: the wake command does.
    Shell shell;
    if (auto reply = shell.call({"lock", "wake"}); !reply || *reply != "ok") (void)quiet({"entropy-system-wake"}, std::chrono::seconds(60));
    return 0;
}

int lid_close(Words) {
    // Locks now, so that the lock is up before logind decides to sleep. A docked lid does not sleep and does not lock.
    auto yes = [](List words) { return quiet(std::move(words)) == 0; };
    if (closed() && !yes({"entropy-hw-external-monitors"}))
        (void)quiet({"entropy-system-lock"}, std::chrono::seconds(60));
    return pass({"entropy-hyprland-monitor-clamshell"});
}

}
