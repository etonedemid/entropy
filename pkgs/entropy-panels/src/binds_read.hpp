// Author: etonedemid
// The list of keys, as entropy-menu-keybindings made it with awk, sort and jq. Line for line the same (tests/panels).
#pragma once
#include <entropy/json.hpp>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace panels {

// What the Lua settings say a key runs: lines of "modmask<tab>description<tab>key<tab>kind<tab>argument" (binds.lua).
struct LuaBinds {
    std::map<std::string, std::string> keys;                                        // "modmask,description" to key
    std::map<std::string, std::pair<std::string, std::string>> runs;                // "modmask,description,key"
};
LuaBinds lua_binds(std::string_view scan);

// What Hyprland's `binds` lists, and the fixed ones: "MODIFIERS\x1fKEY\x1fdescription\x1fdispatcher\x1fargument" each.
std::vector<std::string> bind_records(std::string_view binds, const LuaBinds &lua);

struct Keys {
    std::map<std::string, std::string> codes;       // "20" to "MINUS"
    std::map<std::string, std::string> names;       // the platform's own names for keys
};
// From `xkbcli compile-keymap` and the platform's key-names file.
Keys keys_of(std::string_view keymap, std::string_view platform_names);
void name_key(std::string &record, const Keys &keys);

// Merged, padded and in the menu's order: "chords → action<tab>dispatcher<tab>argument".
std::vector<std::string> menu_lines(const std::vector<std::string> &records);
// The description in the person's language, by the catalog's patterns.
std::string translated(const std::string &line, const Json &catalog);

}
