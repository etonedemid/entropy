// Author: etonedemid
// A theme's files, put together in a folder of their own: the packaged theme, and the person's of the same name over it.
#pragma once
#include <entropy/error.hpp>
#include <string>
#include <vector>

namespace theme {

struct Staged {
    std::vector<std::string> ignored;       // what a stranger's theme brought and may not
};
// FOLDER is empty before. Colors and a wallpaper are made for a theme that has none.
entropy::Result<Staged> stage(const std::string &name, const std::string &folder);
std::string user_theme(std::string_view name);

}
