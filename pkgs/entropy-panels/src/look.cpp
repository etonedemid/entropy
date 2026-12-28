// Author: etonedemid
// Fonts, the switch for animations, and the switch for a touchpad or touchscreen.
#include "panels.hpp"
#include <clocale>
#include <cstring>
#include <entropy/json.hpp>
#include <entropy/socket.hpp>

using namespace entropy;

namespace panels {
namespace {

bool switched(std::string_view name) { return is_file(in_home(".local/state/entropy/toggles/") + std::string(name)); }

bool animations_off() {
    if (is_file(toggle_file("no-animations"))) return true;
    // A session that renders on the CPU turns them off by itself, and only Hyprland knows whether the owner's settings turned them on.
    if (!exists(entropy::environment("XDG_RUNTIME_DIR") + "/hypr/" + entropy::environment("HYPRLAND_INSTANCE_SIGNATURE") + "/entropy-software-rendering")) return false;
    if (switched("animations-without-gpu")) return false;
    const auto answer = Json::parse(hyprland_ask("j/getoption animations:enabled").value_or(std::string()));
    return !(answer && (*answer)["bool"].type == Json::Bool && (*answer)["bool"].flag);
}

}

int font_list(Words) {
    // Spacing 100 is monospace; 90 is dual width, which a terminal draws CJK with.
    std::vector<std::string> names;
    for (const char *spacing : {":spacing=100", ":spacing=90"}) {
        const auto listed = ask({"fc-list", spacing, "-f", "%{family[0]}\n"});
        if (!listed) continue;
        for (std::string_view name : lines(listed->text)) {
            const std::string small = lower(name);
            if (!small.contains("emoji") && !small.contains("signwriting") && small != "entropy") names.emplace_back(name);
        }
    }
    (void)std::setlocale(LC_COLLATE, "");
    std::ranges::sort(names, [](const std::string &a, const std::string &b) { const int by = std::strcoll(a.c_str(), b.c_str()); return by ? by < 0 : a < b; });
    const auto [from, to] = std::ranges::unique(names, [](const std::string &a, const std::string &b) { return !std::strcoll(a.c_str(), b.c_str()); });
    names.erase(from, to);
    for (const auto &name : names) print_line(name);
    return 0;
}

int font_current(Words) {
    const auto found = ask({"fc-match", "monospace", "-f", "%{family}\n"});
    if (!found || found->text.empty()) return 0;
    const std::string_view first = first_line(found->text);
    print_line(first.substr(0, first.find(',')));
    return 0;
}

int animations(Words words) {
    std::string wish = words.empty() || words.front().empty() ? "toggle" : words.front();
    if (wish == "toggle") wish = animations_off() ? "on" : "off";
    else if (wish != "on" && wish != "off") { note("Usage: entropy-toggle-animations [toggle|on|off]"); return 1; }
    const std::string without_gpu = in_home(".local/state/entropy/toggles/animations-without-gpu"), flag = toggle_file("no-animations");
    // The flag records that they are off, so on and off change places on the way through.
    if (wish == "on") {
        if (exists(entropy::environment("XDG_RUNTIME_DIR") + "/hypr/" + entropy::environment("HYPRLAND_INSTANCE_SIGNATURE") + "/entropy-software-rendering")) {
            (void)make_folders(std::string(folder_of(without_gpu)));
            if (Fd fd(open_raw(AT_FDCWD, without_gpu, O_WRONLY | O_CREAT | O_NOCTTY | O_NONBLOCK)); !fd) note("cannot write " + without_gpu);
        }
        ::unlink(flag.c_str());
        reload_hyprland();
    } else {
        ::unlink(without_gpu.c_str());
        const std::string source = desktop_folder() + "/default/hypr/toggles/no-animations.lua";
        const auto lua = read_file(source, text_limit);
        if (!lua) note("Flag not found: no-animations");
        else {
            auto done = make_folders(std::string(folder_of(flag)));
            if (done) done = write_file(flag, *lua);
            if (!done) note(done.error().text);
            reload_hyprland();
        }
    }
    return notify(animation_glyph, phrase(animations_off() ? "animations.disabled" : "animations.enabled"));
}

int input_device(Words words) {
    constexpr std::string_view usage = "Usage: entropy-toggle-input-device <touchpad|touchscreen> [on|off|toggle|cycle]";
    const std::string kind = words.empty() ? "" : words[0], action = words.size() < 2 || words[1].empty() ? "toggle" : words[1];
    if (kind != "touchpad" && kind != "touchscreen") { note(usage); return 1; }
    const bool pad = kind == "touchpad";
    // Kept as plain data, which default/hypr/disabled-input-device.lua reads at every reload. A name from USB is never put into a shell.
    const std::string file = in_home(".local/state/entropy/toggles/hypr/") + kind + "-disabled-name";
    const std::string device = said({"entropy-hw-" + kind});
    auto usable = [&] {
        if (device.empty()) { note("No " + kind + " device found"); return false; }
        if (std::ranges::any_of(device, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) { note("Invalid " + kind + " device name"); return false; }
        return true;
    };
    auto apply = [&](bool on) {
        std::string quoted;
        for (char c : device) {
            if (c == '\\' || c == '"') quoted += '\\';
            quoted += c;
        }
        (void)hyprland_ask("/eval hl.device({ name = \"" + quoted + "\", enabled = " + (on ? "true" : "false") + " })", std::chrono::seconds(10));
    };
    auto show = [&](bool on) {
        return pass({"entropy-osd", "-i", pad ? "touchpad" : "touch", "-m", phrase(std::string("input.") + (pad ? "touchpad" : "touchscreen") + (on ? "Enabled" : "Disabled"))});
    };
    auto enable = [&] {
        ::unlink(file.c_str());      // first: a device that lost its name must not stay off for good
        if (!usable()) return 1;
        apply(true);
        return show(true);
    };
    auto disable = [&] {
        if (!usable()) return 1;
        apply(false);
        auto done = make_folders(std::string(folder_of(file)));
        if (done) done = write_file(file, device + "\n");
        if (!done) note(done.error().text);
        return show(false);
    };
    if (action == "on") return enable();
    if (action == "off") return disable();
    if (action == "cycle") {
        // Off and on lets go of a button that libinput still holds. One that the owner turned off stays off.
        if (is_file(file)) return 0;
        if (!usable()) return 1;
        apply(false), apply(true);
        return 0;
    }
    if (action == "toggle") return is_file(file) ? enable() : disable();
    note(usage);
    return 1;
}

}
