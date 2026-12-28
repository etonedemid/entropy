// Author: etonedemid
// `entropy-start login`: what Hyprland starts when a session begins (autostart.lua). The environment goes first, because services and
// the shell are started with it; then everything side by side, and the owner's own hooks once the desktop stands.
#include "bus.hpp"
#include "pass.hpp"
#include "pattern.hpp"
#include "program.hpp"
#include "shellplace.hpp"
#include "start.hpp"
#include "windows.hpp"

using namespace entropy;
using namespace std::chrono_literals;

namespace start {
namespace {

using Clock = std::chrono::steady_clock;

// As `dbus-update-activation-environment --systemd --all`: what is started by a service or over the bus from here on has the session's
// variables too, its display above all.
bool share_environment() {
    List all;
    for (auto &line : detail::surroundings({})) {
        const std::string_view name = std::string_view(line).substr(0, line.find('='));
        const bool sound = !name.empty() && name.size() < line.size() && !is_digit(name.front()) && std::ranges::all_of(name, is_word) && name != "_";
        std::string_view rest = line;
        while (sound && !rest.empty() && next_letter(rest)) {}
        if (sound && rest.empty()) all.push_back(std::move(line));      // the bus takes nothing but UTF-8
    }
    const Deadline soon(2s);
    auto bus = Bus::open(Bus::of_user(), soon);
    if (!bus) return false;
    Packer units, bodies;
    units.list(4, [&] { for (const auto &line : all) units.text(line); });
    bodies.list(8, [&] {
        for (const auto &line : all) bodies.align(8), bodies.text(std::string_view(line).substr(0, line.find('='))), bodies.text(std::string_view(line).substr(line.find('=') + 1));
    });
    // systemd first: a bus of its kind hands its own on to it.
    const bool one = bus->call({.to = "org.freedesktop.systemd1", .path = "/org/freedesktop/systemd1", .interface = "org.freedesktop.systemd1.Manager", .member = "SetEnvironment", .signature = "as", .body = units.all()}, soon).has_value();
    const bool other = bus->call({.to = "org.freedesktop.DBus", .path = "/org/freedesktop/DBus", .interface = "org.freedesktop.DBus", .member = "UpdateActivationEnvironment", .signature = "a{ss}", .body = bodies.all()}, soon).has_value();
    return one && other;
}

bool has_hook() {
    const std::string hook = in_home(".config/entropy/hooks/post-boot");
    return is_file(hook) || std::ranges::any_of(entries(hook + ".d"), [](const Entry &entry) { return !entry.name.ends_with(".sample") && !entry.name.starts_with('.'); });
}

// Does a graphics card draw? To find out takes a Python and a GL library 120 ms. The answer stays the same until the kernel, a driver
// or the card changes. Only "yes" is kept: without a card the script has more to do at each login.
class Card {
    std::string file, now;
public:
    Card() : file(or_else("XDG_CACHE_HOME", in_home(".cache")) + "/entropy/card") {
        now = text_of("/proc/sys/kernel/osrelease", 256);
        for (const auto &entry : entries("/sys/class/drm"))
            if (entry.name.starts_with("card") && !entry.name.contains('-'))
                now += entry.name + " " + text_of("/sys/class/drm/" + entry.name + "/device/uevent", 4096);
        for (const char *library : {"/usr/lib/libEGL.so.1", "/usr/lib/libEGL_mesa.so.0", "/usr/lib/libgallium.so", "/usr/lib/libEGL_nvidia.so.0", "/usr/lib/gbm"})
            if (auto is = status(library)) now += std::string(library) + " " + std::to_string(is->st_mtim.tv_sec) + "." + std::to_string(is->st_mtim.tv_nsec) + " " + std::to_string(is->st_ino) + "\n";
    }
    [[nodiscard]] bool known() const { return now.contains("DRIVER=") && text_of(file, text_limit) == now; }
    void keep() const { if (now.contains("DRIVER=") && make_folders(std::string(folder_of(file)))) (void)write_file(file, now); }
};

}

int login(Words words) {
    const bool late = !words.empty() && words.front() == "--late";      // Hyprland came back after a crash
    const auto begun = Clock::now();
    std::string report;
    auto mark = [&](std::string_view what) {
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - begun).count();
        report += (report.empty() ? "" : ", ") + std::string(what) + " " + std::to_string(us / 1000) + "." + std::to_string(us / 100 % 10) + " ms";
    };
    if (!share_environment()) (void)finish({"dbus-update-activation-environment", "--systemd", "--all"}, 5s, true);
    mark("environment");

    const std::string socket = shell_socket(usual_root());
    auto answers = [&](ms time) { return ask_shell(socket, {"shell", "ping"}, time).has_value(); };
    // After a crash entropy-session has started it, or is about to.
    if (!late || !(answers(1s) || somebody_restarts())) {
        if (!start_apart(List{"entropy-launch-shell"})) journal("entropy-start", "The shell cannot be started.");
        mark("shell started");
    }

    std::vector<Program> beside;
    auto also = [&](List what) { if (auto started = begin(std::move(what), {}, true)) beside.push_back(std::move(*started)); };
    if (!is_file(state("done/first-run-user"))) also({"/usr/lib/entropy/start/first-login"});
    also({"entropy-powerprofiles-init"});
    const Card card;
    const bool known = card.known();
    if (!known) also({"entropy-hyprland-software-rendering"});
    mark("the rest started");

    // The owner's hooks may put something on the desktop: not before it is there, and at the latest after ten seconds.
    const Deadline enough(10s);
    bool up = false;
    while (!(up = ask_shell(socket, {"shell", "desktopReady"}) == "true") && !enough.over()) std::this_thread::sleep_for(20ms);
    mark(up ? "desktop there" : "desktop not there");
    if (has_hook() && !start_apart(List{"uwsm-app", "--", "entropy-hook", "post-boot"})) journal("entropy-start", "The hook post-boot cannot be started.");
    // The home moved to our names before this desktop began (splash/login-session): a word about it.
    if (is_file(state("moved/tell"))) (void)start_apart(List{"/usr/lib/entropy/entropy-move-home", "--tell"});
    journal("entropy-start", (late ? "Login after a crash of Hyprland: " : "Login: ") + report + ".");

    // The first setup may take minutes, and is its own business. What the others needed is worth a line.
    if (!known) {
        (void)all_ended(beside, Deadline(30s));
        const std::string marker = hyprland_folder() + "/entropy-software-rendering";
        if (!hyprland_folder().empty() && !exists(marker))
            if (auto code = finish({"entropy-hw-software-rendering"}, 5s, true); code && *code == 1) card.keep();
    }
    return 0;
}

}
