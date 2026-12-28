// Author: etonedemid
// Everything that reads what comes from outside and does nothing else: the fuzzer feeds it (tests/safe.d/moves.cpp).
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace moves {

// ~/.local/state/entropy/layouts: the values of the lines "NAME value".
std::vector<std::string> layouts_of(std::string_view file, std::string_view name);
// The number of the workspace in front, out of `hyprctl activeworkspace`.
std::string workspace_in(std::string_view answer);
// "true" or "false" out of `hyprctl -j getoption`, "" when it says neither.
std::string option_bool(std::string_view answer);
// The height of the monitor in front, out of `hyprctl monitors`.
std::optional<long long> focused_height(std::string_view answer);

struct Device {
    std::string path, name;
    std::size_t group = 0;
};
// The video devices of `v4l2-ctl --list-devices`, each with the name of its group.
std::vector<Device> video_devices(std::string_view list);
// `v4l2-ctl --info`: does this device itself take pictures?
bool takes_pictures(std::string_view info);

struct Area {
    long long x = 0, y = 0, width = 0, height = 0;
};
struct Overlay {
    std::string address;
    long long width = 0, height = 0, monitor = 0;
};
std::optional<Overlay> webcam_window(std::string_view clients);
std::optional<Area> monitor_area(std::string_view monitors, long long id);
std::optional<Area> recorded_region(std::string_view file);
Area placed(std::string_view action, const Overlay &now, const Area &anchor);

enum class Lock { idle, locking, secure };
Lock lock_state(std::string_view status);
// How long the sleep may be held, from what busctl says about logind's window.
long long budget_ms(std::string_view busctl);
inline constexpr long long budget_cap_ms = 12000;

// -- the screensaver's text
inline constexpr std::size_t saver_rows = 64, saver_columns = 200, saver_read = 64U << 10U;
// The text as the screensaver draws it: lines of one character to a column, a wide one followed by '\x01' for its second column.
// Escape sequences, control and invisible characters are gone, tabs are spaces, the common indent and empty lines around are cut.
// "" for a file that is no text (it has a zero byte) or shows nothing.
std::string saver_text(std::string_view file);

// -- keybindings
std::string tmux_records(std::string_view listed);
bool tmux_cacheable(std::string_view config);
std::string herdr_records(std::string_view defaults, std::string_view config);

}
