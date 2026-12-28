// Author: etonedemid
// A change of theme, from its name to the last program that hears of it.
#pragma once
#include <string>
#include <vector>

namespace theme {

struct Wishes {
    bool headless = false;          // no session: the files, and nothing that needs a screen
    bool keep_wallpaper = false;
    bool wait = false;              // return when every program has the colors, not when the screen does
    bool careful_reload = false;    // leave a Hyprland alone whose program an update has replaced
    bool same = false;              // no change: the theme that is there, once more
};
int set_theme(const std::string &name, const Wishes &wishes);
int refresh_theme();
Wishes wishes_around();             // from ENTROPY_THEME_HEADLESS, _SKIP_BACKGROUND, _WAIT and ENTROPY_RELOAD_SKIP_REPLACED

}
