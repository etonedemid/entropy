// Author: etonedemid
// A tray item's own menu, for programs that publish none on the bus, such as Windows ones under Wine: Quickshell shows only the bus's
// menus, so the program is asked to draw its own at the pointer. And a character of the emoji panel, typed into the window in front.
#include "desk.hpp"
#include "g.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <entropy/hypr.hpp>
#include <entropy/run.hpp>

using namespace entropy;
using std::chrono::milliseconds;

namespace desk {

namespace {

constexpr int patience = 1000;      // for each answer; all are asked at once

struct Item {
    std::string service, path;
    bool answered = false;
    std::string id{};
};

Own<GVariant> call(GDBusConnection *bus, const Item &to, const char *interface, const char *method, GVariant *with) {
    return own(g_dbus_connection_call_sync(bus, to.service.c_str(), to.path.c_str(), interface, method, with, nullptr, G_DBUS_CALL_FLAGS_NONE, patience, nullptr, nullptr));
}
Own<GVariant> inside(GVariant *of, gsize at) { return own(g_variant_get_child_value(of, at)); }

std::vector<Item> items(GDBusConnection *bus) {
    const auto answer = call(bus, {"org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher"}, "org.freedesktop.DBus.Properties", "Get",
                             g_variant_new("(ss)", "org.kde.StatusNotifierWatcher", "RegisteredStatusNotifierItems"));
    if (!answer || !g_variant_is_of_type(answer.get(), G_VARIANT_TYPE("(v)"))) return {};
    const auto list = own(g_variant_get_variant(inside(answer.get(), 0).get()));
    if (!g_variant_is_of_type(list.get(), G_VARIANT_TYPE_STRING_ARRAY)) return {};
    std::vector<Item> out;
    for (gsize i = 0; i < std::min<gsize>(g_variant_n_children(list.get()), 1000); ++i) {
        const auto one = inside(list.get(), i);
        const std::string name = said(g_variant_get_string(one.get(), nullptr));
        const std::size_t slash = name.find('/');
        Item item{name.substr(0, slash), slash == std::string::npos ? "/StatusNotifierItem" : name.substr(slash)};
        if (g_dbus_is_name(item.service.c_str()) && g_variant_is_object_path(item.path.c_str())) out.push_back(std::move(item));
    }
    return out;
}

void ask_all(GDBusConnection *bus, std::vector<Item> &all) {
    struct Waiting { const Turn turn; std::size_t left; } waiting{{}, all.size()};
    struct Asked { Item &item; Waiting &all; };
    std::vector<Asked> asked;
    asked.reserve(all.size());
    for (Item &item : all) asked.push_back({item, waiting});
    for (Asked &one : asked)
        g_dbus_connection_call(bus, one.item.service.c_str(), one.item.path.c_str(), "org.freedesktop.DBus.Properties", "GetAll",
                               g_variant_new("(s)", "org.kde.StatusNotifierItem"), G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, patience, nullptr,
                               [](GObject *of, GAsyncResult *got, gpointer to) {
            Asked &ours = *static_cast<Asked *>(to);
            if (const auto answer = own(g_dbus_connection_call_finish(G_DBUS_CONNECTION(of), got, nullptr))) {
                ours.item.answered = true;
                const auto id = own(g_variant_lookup_value(inside(answer.get(), 0).get(), "Id", G_VARIANT_TYPE_STRING));
                if (id) ours.item.id = said(g_variant_get_string(id.get(), nullptr));
            }
            if (--ours.all.left == 0) ours.all.turn.end();
        }, &one);
    // Every call ends by itself, and each has its place in ASKED until then.
    while (waiting.left > 0) waiting.turn.run(milliseconds(patience * 2));
}

// Wine programs run Wine's loader, or an emulator running it, whatever the Windows program is called. A silent item is only ruled out
// when it is proven to run something else.
bool maybe_wine(GDBusConnection *bus, const std::string &service) {
    const auto answer = call(bus, {"org.freedesktop.DBus", "/org/freedesktop/DBus"}, "org.freedesktop.DBus", "GetConnectionUnixProcessID", g_variant_new("(s)", service.c_str()));
    if (!answer || !g_variant_is_of_type(answer.get(), G_VARIANT_TYPE("(u)"))) return true;
    std::string program = link_text("/proc/" + std::to_string(g_variant_get_uint32(inside(answer.get(), 0).get())) + "/exe");
    constexpr std::string_view replaced = " (deleted)";      // by an update since it started
    if (program.ends_with(replaced)) program.resize(program.size() - replaced.size());
    const std::string_view name = base_name(program);
    constexpr std::array<std::string_view, 7> wine{"", "wine", "wine64", "wine-preloader", "wine64-preloader", "box64", "box86"};
    return std::ranges::contains(wine, name) || name.starts_with("FEX");
}

std::optional<Json> hyprland(std::string_view what) {
    const auto answer = hyprland_ask(what);
    return answer ? Json::parse(*answer) : std::nullopt;
}

// Wine wants the pointer's place as Xwayland counts it: from Hyprland's layout to the output it is on there.
std::pair<int, int> pointer() {
    const auto at = hyprland("j/cursorpos"), screens = hyprland("j/monitors");
    if (!at || !screens) return {0, 0};
    const double x = (*at)["x"].num(), y = (*at)["y"].num();
    for (const Json &screen : screens->items) {
        const double scale = screen["scale"].num(), left = screen["x"].num(), top = screen["y"].num();
        if (!(scale > 0)) continue;
        // The size is the one before a quarter turn.
        const bool turned = screen["transform"].integer() % 2 != 0;
        const double wide = screen[turned ? "height" : "width"].num() / scale, high = screen[turned ? "width" : "height"].num() / scale;
        if (!(x >= left && y >= top && x < left + wide && y < top + high)) continue;
        const auto list = run({.words = {"xrandr", "--listmonitors"}, .time = milliseconds(2000), .answer = true});
        if (!list) return {0, 0};
        for (const auto line : lines(list->text)) {
            // " 0: +DP-1 2560/600x1440/340+0+0  DP-1"
            const auto fields = words(line);
            if (fields.size() < 3 || fields.back() != screen["name"].text) continue;
            const std::string_view place = fields[2];
            const std::size_t slash = place.find('/'), one = place.find('+'), two = place.find('+', one == std::string_view::npos ? one : one + 1);
            if (slash == std::string_view::npos || two == std::string_view::npos) return {0, 0};
            const auto width = number<int>(place.substr(0, slash)), from = number<int>(place.substr(one + 1, two - one - 1)), over = number<int>(place.substr(two + 1));
            if (!width || !from || !over) return {0, 0};
            const double factor = *width / wide;
            const auto whole = [](double value) { return static_cast<int>(std::clamp(value, -1e6, 1e6)); };
            return {whole(*from + (x - left) * factor), whole(*over + (y - top) * factor)};
        }
        return {0, 0};
    }
    return {0, 0};
}

}

int tray_menu(Words words) {
    const auto complain = [](const std::string &text) { (void)write_all(STDERR_FILENO, "entropy-tray-context-menu: " + text + "\n", "it"); return 1; };
    if (words.empty() || words.front().empty()) return complain("item id required");
    const std::string &wanted = words.front();
    Problem wrong;
    const auto bus = own(g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, wrong.at()));
    if (!bus) return complain(wrong.text());
    auto all = items(bus.get());
    if (!all.empty()) ask_all(bus.get(), all);
    // Wine builds Ids from window handles, so programs in two prefixes can share one, and nothing tells them apart. No guessing: no menu
    // when two match, or when one that did not answer might be another Wine program with this Id.
    const Item *found = nullptr;
    int matches = 0, silent = 0;
    for (const Item &item : all) {
        if (item.answered && item.id == wanted) ++matches, found = &item;
        if (!item.answered && wanted.starts_with("wine-") && maybe_wine(bus.get(), item.service)) ++silent;
    }
    if (matches != 1 || silent) return complain(std::to_string(matches) + " tray items have Id " + wanted + ", " + std::to_string(silent) + " possible Wine apps didn't answer");
    const auto [x, y] = pointer();
    const auto done = own(g_dbus_connection_call_sync(bus.get(), found->service.c_str(), found->path.c_str(), "org.kde.StatusNotifierItem", "ContextMenu",
                                                      g_variant_new("(ii)", x, y), nullptr, G_DBUS_CALL_FLAGS_NONE, patience, nullptr, wrong.at()));
    return done ? 0 : complain(wrong.text());
}

int insert_emoji(Words words) {
    if (words.empty() || words.front().empty()) return 1;
    // Marked as a secret, so that no history keeps it. It is there as long as this object.
    const auto copied = start({.words = {"wl-copy", "--type", "text/plain", "--sensitive", "--foreground"}, .input = words.front()});
    if (!copied) return tell(copied.error());
    // wtype waits itself: a window has to hear of its keyboard first, or half of the time the Shift is lost.
    (void)run({.words = {"wtype", "-s", "150", "-M", "shift", "-k", "Insert", "-m", "shift"}, .time = milliseconds(5000)});
    (void)::poll(nullptr, 0, 200);      // the window reads it now
    return 0;
}

}
