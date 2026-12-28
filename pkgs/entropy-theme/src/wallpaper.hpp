// Author: etonedemid
// Which wallpaper, and how it gets on the screen. The shell draws the change; it is told by a call.
#pragma once
#include <entropy/shell.hpp>

namespace theme {

bool is_video(std::string_view path);
// Pictures and videos in FOLDERS, as "FOLDER/NAME", in the order the pickers show them.
std::vector<std::string> wallpapers(const std::vector<std::string> &folders);
// The clip that plays before a wallpaper: intros/NAME.mp4 beside it. "" when there is none.
std::string intro_of(const std::string &wallpaper);
bool intros_on();       // the person wants them, and Hyprland animates

int set_wallpaper(const std::string &path);
int next_wallpaper();
int print_wallpaper();
void no_wallpaper_notice();
// Thumbnails for the picker, where some are missing: started, and left to itself.
void warm_thumbnails();

}
