// Author: etonedemid
// entropy-dock: where the dock is, when it is out and which apps stay in it.
#include "shellfile.hpp"

namespace settings {
namespace {

constexpr std::string_view usage = R"(Usage: entropy dock <command> [args...]

  position [top|bottom|left|right]     Dock position; prints the current one
                                       when given none
  visibility [always|first-app|hidden|off]
                                       When the dock is out: always, until the
                                       workspace has a window, only while the
                                       pointer is at its edge, or never; prints
                                       the setting when given none
  background [auto|glassy|none]        Dock background: glassy stands the
                                       icons on a shelf that blurs what is
                                       behind the dock, none leaves them
                                       clear, and auto is clear until the
                                       workspace has a window; prints the
                                       setting when given none
  pinned [<desktop-id>...]             Pinned desktop ids in dock order; prints
                                       them one per line when given none
  pin <desktop-id>                     Keep an app in the dock
  unpin <desktop-id>                   Remove an app from the dock
  defaults                             Restore the default dock settings and
                                       pinned apps
)";

std::string visibility_of(const Json &doc) {
    const Json &dock = doc["dock"], &set = dock["visibility"], &autohide = dock["autohide"];
    if (!nothing(set)) return raw(set);
    return autohide.type == Json::Bool && autohide.flag ? "hidden" : "first-app";
}
std::string background_of(const Json &doc) {
    const Json &dock = doc["dock"], &set = dock["background"], &backdrop = dock["backdrop"];
    if (!nothing(set)) return raw(set);
    return backdrop.type == Json::Bool ? backdrop.flag ? "glassy" : "none" : "auto";
}
Result<Json> current() {
    auto doc = shell_read(shell_source());
    if (!doc) return doc;
    if (const Json &dock = (*doc)["dock"]; dock.type != Json::Null && !dock.is_object()) return fail(shell_source() + ": \"dock\" is not a set of names and values");
    return doc;
}
int reading(const std::function<int(const Json &)> &use) {
    auto doc = current();
    return doc ? use(*doc) : fail_as(doc.error().text, 5);
}
// The toggle follows a dock that is turned on and may show its shelf. A shell.json that cannot be read changes nothing.
// The shell syncs as it starts, which an update does right after replacing Hyprland: that one picks the toggle up later.
bool sync_glass() {
    return sync_flag("dock-glassy.lua", []() -> std::optional<bool> {
        auto doc = current();
        if (!doc) return std::nullopt;
        return background_of(*doc) != "none" && visibility_of(*doc) != "off";
    }, {"ENTROPY_RELOAD_SKIP_REPLACED=1"});
}
int no_blur() { return fail_as("could not change the blur behind the dock"); }

// Minimized windows wait for the dock to bring them back, so with it off they return to the workspaces they left.
void restore_minimized() {
    auto clients = Json::parse(capture({"hyprctl", "clients", "-j"}, seconds(10), false, 8U << 20U).text);
    if (!clients) return;
    constexpr std::string_view from = "entropy-minimized-from-";
    for (const Json &window : clients->items) {
        if (window["workspace"]["name"] != Json("special:minimized")) continue;
        const std::string address = window["address"].str();
        for (const Json &tag : window["tags"].items) {
            std::string_view text = tag.text;
            if (!text.starts_with(from) || text.size() == from.size() || !std::ranges::all_of(text.substr(from.size()), is_digit)) continue;
            // The address goes into a line of Lua: only what an address is made of.
            if (std::ranges::all_of(address, is_word))
                (void)capture({"hyprctl", "dispatch", "hl.dsp.window.move({ workspace = \"" + std::string(text.substr(from.size())) + "\", follow = false, window = \"address:" + address + "\" })"});
            break;
        }
    }
}

using Edit = std::function<Result<>(Json &dock, Json &doc)>;
int commit(const Edit &edit) {
    return shell_commit([&](Json &doc) -> Result<> {
        if (auto dock = section(doc, "dock"); !dock) return std::unexpected(std::move(dock.error()));
        return edit(*doc.find("dock"), doc);
    });
}
// Keys of the past go when the new one is set.
int choose(const std::string &key, const std::string &value, std::string_view old) {
    return commit([&](Json &dock, Json &) -> Result<> {
        dock.set(key, value);
        dock.erase(old);
        return {};
    });
}

// .dock.pinned // defaults.dock.pinned // []: a shell.json without pins of its own starts from the default ones.
Result<Json> pinned_of(const Json &doc) {
    Json pins = doc["dock"]["pinned"];
    if (nothing(pins)) {
        auto shipped = shell_read(shell_defaults());
        if (!shipped) return std::unexpected(std::move(shipped.error()));
        pins = (*shipped)["dock"]["pinned"];
        if (nothing(pins)) pins = Json::array();
    }
    if (pins.type != Json::Array) return fail(shell_config() + ": \"pinned\" is not a list; left as it is");
    return pins;
}
void add_once(Json &list, const std::string &id) {
    if (std::ranges::find(list.items, Json(id)) == list.items.end()) list.push(Json(id));
}
std::optional<std::string> desktop_id(Words words) {
    if (words.size() != 1) { fail_as("takes a single desktop id"); return std::nullopt; }
    std::string id = words[0];
    if (id.ends_with(".desktop")) id.resize(id.size() - 8);
    while (id.ends_with('\n')) id.pop_back();
    if (id.empty()) { fail_as("desktop id must not be empty"); return std::nullopt; }
    return id;
}

int position(Words words) {
    if (words.empty())
        return reading([](const Json &doc) { const Json &at = doc["dock"]["position"]; return say(nothing(at) ? "bottom" : raw(at)); });
    const std::string &at = words[0];
    if (words.size() != 1) return fail_as("position takes a single value");
    if (at != "top" && at != "bottom" && at != "left" && at != "right") return fail_as("position must be top, bottom, left, or right");
    int code = commit([&](Json &dock, Json &) -> Result<> { dock.set("position", at); return {}; });
    return code ? code : say("Dock position set to " + at);
}
int visibility(Words words) {
    if (words.empty()) return reading([](const Json &doc) { return say(visibility_of(doc)); });
    const std::string &to = words[0];
    if (words.size() != 1) return fail_as("visibility takes a single value");
    if (to != "always" && to != "first-app" && to != "hidden" && to != "off") return fail_as("visibility must be always, first-app, hidden, or off");
    if (int code = choose("visibility", to, "autohide")) return code;
    if (to == "off") restore_minimized();
    if (!sync_glass()) return no_blur();
    return say("Dock visibility set to " + to);
}
int background(Words words) {
    if (words.empty()) return reading([](const Json &doc) { return say(background_of(doc)); });
    const std::string &to = words[0];
    if (words.size() != 1) return fail_as("background takes a single value");
    if (to != "auto" && to != "glassy" && to != "none") return fail_as("background must be auto, glassy, or none");
    if (int code = choose("background", to, "backdrop")) return code;
    if (!sync_glass()) return no_blur();
    return say("Dock background set to " + to);
}
int pinned(Words words) {
    if (words.empty())
        return reading([](const Json &doc) {
            auto pins = pinned_of(doc);
            if (!pins) return fail_as(pins.error().text, 5);
            int code = 0;
            for (const Json &id : pins->items) code |= say(raw(id));
            return code;
        });
    Json ids = Json::array();
    for (const std::string &word : words) {
        const std::array<std::string, 1> one{word};
        auto id = desktop_id(one);
        if (!id) return 1;
        add_once(ids, *id);
    }
    int code = commit([&](Json &dock, Json &) -> Result<> { dock.set("pinned", ids); return {}; });
    return code ? code : say("Set the apps pinned to the dock");
}
int pin(Words words, bool in) {
    auto id = desktop_id(words);
    if (!id) return 1;
    int code = commit([&](Json &dock, Json &doc) -> Result<> {
        auto pins = pinned_of(doc);
        if (!pins) return std::unexpected(std::move(pins.error()));
        if (in) add_once(*pins, *id);
        else std::erase(pins->items, Json(*id));
        dock.set("pinned", std::move(*pins));
        return {};
    });
    if (code) return code;
    return say((in ? "Pinned " : "Unpinned ") + *id + (in ? " to the dock" : " from the dock"));
}
int defaults(Words words) {
    if (!words.empty()) return fail_as("defaults does not take arguments");
    int code = shell_commit([](Json &doc) -> Result<> {
        auto shipped = shell_read(shell_defaults());
        if (!shipped) return std::unexpected(std::move(shipped.error()));
        doc.set("dock", (*shipped)["dock"]);
        return {};
    });
    if (code) return code;
    if (!sync_glass()) return no_blur();
    return say("Dock restored to defaults");
}

}

int dock(Words words) {
    const std::string command = words.empty() ? std::string() : words[0];
    if (!words.empty()) words = words.subspan(1);
    if (command == "position") return position(words);
    if (command == "visibility") return visibility(words);
    if (command == "background") return background(words);
    if (command == "sync-glass") return sync_glass() ? 0 : no_blur();
    if (command == "pinned") return pinned(words);
    if (command == "pin") return pin(words, true);
    if (command == "unpin") return pin(words, false);
    if (command == "defaults") return defaults(words);
    if (command == "-h" || command == "--help" || command == "help") return put(1, usage) ? 0 : 1;
    put(2, usage);
    return 1;
}

}
