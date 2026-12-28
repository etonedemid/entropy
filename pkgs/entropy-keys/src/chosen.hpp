// Author: etonedemid
// Where the XDG specifications look for settings and desktop entries, in their order.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace keys {

std::vector<std::string> config_folders();
std::vector<std::string> data_folders();
std::vector<std::string> desktops();        // XDG_CURRENT_DESKTOP, in small letters
std::string_view without_return(std::string_view line);

// What a mimeapps.list says about links: the entries behind x-scheme-handler/http.
std::optional<std::string> default_http(std::string_view list);

}
