// Author: etonedemid
// Corners and see-through windows: toggle files that Hyprland loads after every theme.
#include "common.hpp"
#include <entropy/json.hpp>
#include <entropy/lock.hpp>

namespace settings {
namespace {

std::string toggle(std::string_view name) { return state_home() + "/entropy/toggles/hypr/" + std::string(name) + ".lua"; }
// The new choice before the old one goes, so that a failed save keeps it. CHOSEN "" keeps none.
bool choose(std::string_view kind, std::string_view chosen, std::initializer_list<std::string_view> all) {
    if (!chosen.empty()) {
        const std::string name = std::string(kind) + std::string(chosen), from = entropy_path() + "/default/hypr/toggles/" + name + ".lua", to = toggle(name);
        auto text = read_file(from, small_file);
        if (!text) { fail_as(text.error().text); return false; }
        if (auto made = make_folders(std::string(folder_of(to))); !made) { fail_as(made.error().text); return false; }
        if (auto done = save(to, *text); !done) { fail_as(done.error().text); return false; }
    }
    for (std::string_view other : all)
        if (other != chosen && ::unlink(toggle(std::string(kind) + std::string(other)).c_str()) && errno != ENOENT) return false;
    return true;
}
std::string mode_now() { return is_file(toggle("window-opaque")) ? "opaque" : is_file(toggle("window-glassy")) ? "glassy" : "transparent"; }
bool save_mode(const std::string &mode) { return choose("window-", mode == "transparent" ? "" : std::string_view(mode), {"opaque", "glassy"}); }

}

int corners(Words words) {
    if (words.empty()) return say(is_file(toggle("corners-sharp")) ? "sharp" : is_file(toggle("corners-rounded")) ? "rounded" : "theme");
    const std::string &to = words[0];
    if (to != "theme" && to != "sharp" && to != "rounded") return complain("Usage: entropy-hyprland-corners [theme|sharp|rounded]");
    const std::string label = translated({to == "theme" ? "corners.followTheme" : "corners." + to});
    if (!choose("corners-", to == "theme" ? "" : std::string_view(to), {"sharp", "rounded"})) return 1;
    through({"entropy-restart-hyprctl"}, seconds(60));
    // T3 Code reads the new rounding from Hyprland, so it follows after the reload.
    through({"entropy-theme-set-t3code"}, seconds(60));
    return notify({"-g", "\xf3\xb0\x98\x87", label});
}

int transparency(Words words) {
    if (words.empty()) return say(mode_now());
    const std::string &to = words[0];
    if (to != "opaque" && to != "transparent" && to != "glassy") return complain("Usage: entropy-hyprland-window-transparency [opaque|transparent|glassy]");
    {
        // A theme switch writes the next theme's terminal files from the saved choice: both happen under its lock.
        auto lock = Lock::take(runtime_dir() + "/entropy-theme-set.lock", Deadline(minutes(2)));
        if (!lock) return fail_as(lock.error().text);
        // A choice whose glass cannot be written is taken back: the saved choice is always the one on screen.
        const std::string previous = mode_now();
        if (!save_mode(to)) return 1;
        if (through({"entropy-theme-set-glass"}, seconds(60))) {
            save_mode(previous);
            through({"entropy-theme-set-glass"}, seconds(60));
            return 1;
        }
    }
    through({"entropy-restart-hyprctl"}, seconds(60));
    through({"entropy-restart-terminal"}, seconds(60));
    through({"entropy-theme-set-foot"}, seconds(60));
    return through({"entropy-restart-btop"}, seconds(60));
}

// The focused window, see-through or solid.
int transparency_toggle(Words) {
    const Answer active = capture({"hyprctl", "activewindow", "-j"}, seconds(5));
    if (active.code) return active.text.empty() ? active.code : complain(active.text, active.code);
    if (active.text.empty()) return 0;
    auto window = Json::parse(active.text);
    if (!window) return fail_as("hyprctl named no window: " + active.text.substr(0, 200), 5);
    const Json &address = (*window)["address"];
    if (!address.is_string() || address.text.empty()) return 0;
    if (!std::ranges::all_of(address.text, is_word)) return fail_as("that is no address of a window");
    const std::string name = "address:" + address.text;
    const Answer opacity = capture({"hyprctl", "getprop", name, "opacity"}, seconds(5));
    if (opacity.code) return opacity.code;
    const Answer inactive = capture({"hyprctl", "getprop", name, "opacity_inactive"}, seconds(5));
    if (inactive.code) return inactive.code;
    auto dispatch = [](const std::string &what) { return through({"hyprctl", "dispatch", what}, seconds(5)); };
    if (opacity.text == "1" && inactive.text == "1") {
        if (int code = dispatch("hl.dsp.window.tag({ window = \"" + name + "\", tag = \"+transparent\" })")) return code;
        return dispatch("hl.dsp.window.set_prop({ window = \"" + name + "\", prop = \"opaque\", value = \"false\" })");
    }
    return dispatch("hl.dsp.window.set_prop({ window = \"" + name + "\", prop = \"opaque\", value = \"toggle\" })");
}

}
