// Author: etonedemid
// What is worked out about screens, without asking anybody: scales, modes, where each screen goes, and the file of saved settings.
#pragma once
#include <entropy/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace panels {

bool plain_name(std::string_view name);                     // [A-Za-z0-9._-]+
bool is_amount(std::string_view text);                      // [0-9]+([.][0-9]+)?
bool is_size(std::string_view text);                        // WxH
bool is_mode(std::string_view text);                        // WxH or WxH@RATE
bool is_place(std::string_view text);                       // -?X x -?Y
bool internal_screen(std::string_view name);                // eDP-, LVDS-, DSI-
std::string g6(double value);                               // as printf's %g

// A monitor as `j/monitors` tells it. Numbers keep the text they came as, as jq keeps them.
struct Screen {
    std::string name, description, mirror = "none", scale_text = "null", width_text = "null", height_text = "null", rate_text = "null";
    double x = 0, y = 0, width = 0, height = 0, scale = 0;
    long id = -1, transform = 0;
    bool focused = false, disabled = false, apple = false;      // apple: one of Apple's own displays
    std::vector<std::string> modes;
};
std::optional<std::vector<Screen>> screens_in(std::string_view text);

// The nearest scale upwards that divides the mode into whole pixels. 0 for a size that is none.
double clean_scale(double scale, double width, double height);
// The next or the previous of the panel's steps from NOW: its label, as the script printed it.
std::string scale_step(double now, double width, double height, bool up);
// "2880x1800@120" of what the screen offers for SIZE and, when not empty, RATE.
std::optional<std::string> mode_for(const std::vector<std::string> &modes, std::string_view size, std::string_view rate);

struct Resize {
    std::string name;
    double old_width = 0, old_height = 0, old_scale = 1, new_width = 0, new_height = 0, new_scale = 1;
};
// "NAME=XxY" for every screen after one changed its size, in the order they are moved.
std::vector<std::string> arrangement(const std::vector<Screen> &screens, const Resize &change);

// The file of saved settings with the line of IDENTITY replaced; empty MODE, PLACE and TURN keep what was saved.
std::string saved_with(std::string_view file, std::string_view identity, std::string mode, std::string place, std::string_view scale, std::string turn);
// What entropy-monitor-state prints of the monitors, apart from brightness.
struct State {
    std::string internal, external, internal_on, mirrored, focused;
};
State state_of(const std::vector<Screen> &screens);
// The list for the panel as jq -c wrote it. LEVELS: names and percentages.
std::optional<std::string> panel_list(std::string_view monitors_all, const std::vector<std::pair<std::string, long>> &levels);

}
