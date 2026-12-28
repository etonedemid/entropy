// Entropy's windows: title bars, and what the pointer does with them. See docs/windows.md.
// Author: etonedemid
//
// The plugin only draws and reports. Where windows open, snap and go is decided in Lua (/usr/share/entropy/hypr), which
// also works without it: a mistake there is a message, a mistake here is the end of the session.
#include "bar.hpp"
#include "names.hpp"
#include <malloc.h>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

using namespace Entropy;

static std::vector<CHyprSignalListener> listeners;
static SP<CEventLoopTimer>              tidy, room;

#ifdef __clang__
#pragma clang diagnostic ignored "-Wreturn-type-c-linkage" // Hyprland's API wants C++ types from C functions
#endif

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

// What Lua calls. A wrong argument is reported by jumping back into Lua, past everything in between: so the arguments are read
// first, before there is anything to clean up and outside of guarded().

// outline(x, y, w, h) shows it, outline() hides it.
static int luaOutline(lua_State* L) {
    std::array<double, 4> box = {};
    if (lua_gettop(L) >= 4) {
        for (int i = 1; double& side : box)
            side = luaL_checknumber(L, i++);
    }
    guarded("outline()", [&] {
        const auto [X, Y, W, H] = box;
        setOutline({X, Y, W, H});
    });
    return 0;
}

// The first argument, "0x55...".
static uint64_t addressIn(lua_State* L) {
    uint64_t         address = 0;
    std::string_view text    = luaL_checkstring(L, 1);
    if (text.starts_with("0x"))
        text.remove_prefix(2);
    std::from_chars(text.begin(), text.end(), address, 16);
    return address;
}

static PHLWINDOW windowAt(uint64_t address) {
    for (const auto& W : Desktop::windowState()->windows()) {
        if (rc<uint64_t>(W.get()) == address)
            return W;
    }
    return nullptr;
}

// frame("0x55...") -> left, top, right, bottom: how far bar and frame reach beyond the program's own window.
static int luaFrame(lua_State* L) {
    const auto ADDRESS = addressIn(L);
    using Sides        = std::optional<std::array<double, 4>>;
    const Sides SIDES  = guarded("frame()", [&] -> Sides {
        const auto W = windowAt(ADDRESS);
        if (!W)
            return std::nullopt;
        const auto E = g_pDecorationPositioner->getWindowDecorationReserved(W);
        return std::array{E.topLeft.x, E.topLeft.y, E.bottomRight.x, E.bottomRight.y};
    }, std::nullopt);
    if (!SIDES)
        return 0;
    for (const double SIDE : *SIDES)
        lua_pushnumber(L, SIDE);
    return 4;
}

struct SFacts {
    std::string parent, told;
    bool        dialog = false, bar = false;
};

// facts("0x55...") -> what Hyprland does not tell Lua by itself: { parent = "0x55...", dialog = true, bar = true, told = "..." }
static int luaFacts(lua_State* L) {
    const auto ADDRESS = addressIn(L);
    const auto FACTS   = guarded("facts()", [&] -> std::optional<SFacts> {
        const auto W = windowAt(ADDRESS);
        if (!W)
            return std::nullopt;
        SFacts found;
        if (const auto PARENT = W->backend().parent())
            found.parent = std::format("0x{:x}", rc<uintptr_t>(PARENT.get()));
        found.dialog          = W->suggestsFloat() || W->backend().traits().modal;
        const auto* const BAR = barOf(W);
        found.bar             = BAR && BAR->shown();
        found.told            = toldTo(W);
        return found;
    }, std::nullopt);
    if (!FACTS)
        return 0;
    lua_newtable(L);
    if (!FACTS->parent.empty()) {
        lua_pushstring(L, FACTS->parent.c_str());
        lua_setfield(L, -2, "parent");
    }
    lua_pushboolean(L, FACTS->dialog);
    lua_setfield(L, -2, "dialog");
    lua_pushboolean(L, FACTS->bar);
    lua_setfield(L, -2, "bar");
    lua_pushstring(L, FACTS->told.c_str());
    lua_setfield(L, -2, "told");
    return 1;
}

// maximized("0x55...", true): what the program is to believe about itself.
static int luaMaximized(lua_State* L) {
    const auto ADDRESS = addressIn(L);
    const bool ON      = lua_toboolean(L, 2);
    guarded("maximized()", [&] {
        if (auto* const BAR = barOf(windowAt(ADDRESS)))
            BAR->tellMaximized(ON);
    });
    return 0;
}

// unfocus(): no window has the keyboard. Hyprland leaves it to the last one, even when that is put away.
static int luaUnfocus(lua_State*) {
    guarded("unfocus()", [] { Desktop::focusState()->fullWindowFocus(nullptr, Desktop::FOCUS_REASON_OTHER); });
    return 0;
}

// above("entropy-bar", "DP-1", true): this panel lies in front of a full screen window there, or below it again. A panel can
// not do that by itself: while it is out of sight it is given no frame, and without one nothing it asks for is heard.
static void putAbove(std::string_view panel, std::string_view where, bool on) {
    bool changed = false;
    for (const auto& M : State::monitorState()->monitors()) {
        if (!M || M->m_name != where)
            continue;
        for (const auto& REF : M->m_layerSurfaceLayers.at(ZWLR_LAYER_SHELL_V1_LAYER_TOP)) {
            const auto LS = REF.lock();
            if (!LS || !LS->mapped() || LS->m_namespace != panel || sc<bool>(LS->m_flags & Desktop::View::LAYER_FLAG_ABOVE_FULLSCREEN) == on)
                continue;
            if (on)
                LS->m_flags |= Desktop::View::LAYER_FLAG_ABOVE_FULLSCREEN;
            else
                LS->m_flags &= ~Desktop::View::LAYER_FLAG_ABOVE_FULLSCREEN;
            *LS->alpha()[Desktop::View::LS_ALPHA_FADE] = LS->isHiddenByFullscreen(M) ? 0.F : 1.F;
            g_pHyprRenderer->damageMonitor(M);
            changed = true;
        }
    }
    if (changed) // what the pointer is over; not in the loop, because whoever hears of it may open or close a panel
        g_pInputManager->simulateMouseMovement();
}

static int luaAbove(lua_State* L) {
    const std::string_view PANEL = luaL_checkstring(L, 1), WHERE = luaL_checkstring(L, 2);
    const bool             ON = lua_toboolean(L, 3);
    guarded("above()", [&] { putAbove(PANEL, WHERE, ON); });
    return 0;
}

// X programs place their own notices and menus: Steam's notifications go to the lowest corner they are told is free. Hyprland
// (0.57.2) tells them only when it arranges the screens, and that is before the bar and before Xwayland. With several screens
// it tells nothing; the one box that X has for this then reaches around what is free on each of them.
// Steam asks once, when it starts. So this has to be there early: while Xwayland is on its way we look again every second.
static int  looks = 0;
static void tellRoom(bool again) {
    static CBox           told;
    static const CXWM*    toldTo = nullptr;
    static CConfigValue<Config::INTEGER> zeroScaling("xwayland:force_zero_scaling");
    CXWM* const           WM = g_pXWayland ? g_pXWayland->m_wm.get() : nullptr;
    if (!WM) {
        if (again && looks-- > 0)
            room->updateTimeout(std::chrono::seconds{1});
        return;
    }
    std::optional<std::array<double, 4>> free; // left, top, right, bottom
    for (const auto& M : State::monitorState()->monitors()) {
        if (!M)
            continue;
        CBox box = M->logicalBoxMinusReserved().translate(-M->m_position);
        if (*zeroScaling)
            box.scale(M->m_scale);
        box.translate(M->m_xwaylandPosition).round();
        if (!free)
            free = {box.x, box.y, box.x + box.w, box.y + box.h};
        else
            free = {std::min((*free)[0], box.x), std::min((*free)[1], box.y), std::max((*free)[2], box.x + box.w), std::max((*free)[3], box.y + box.h)};
    }
    const CBox NOW = free ? CBox{(*free)[0], (*free)[1], (*free)[2] - (*free)[0], (*free)[3] - (*free)[1]} : CBox{};
    if (!again && WM == toldTo && NOW == told)
        return;
    WM->updateWorkArea(sc<int>(NOW.x), sc<int>(NOW.y), sc<int>(NOW.w), sc<int>(NOW.h));
    told   = NOW;
    toldTo = WM;
}

static void lookSoon() {
    looks = 30;
    if (room)
        room->updateTimeout(std::chrono::milliseconds{100});
}

static void redrawAll() {
    forgetLetters();
    for (const auto& W : Desktop::windowState()->windows()) {
        if (auto* const BAR = barOf(W)) {
            BAR->reconsider();
            BAR->forget();
            g_pDecorationPositioner->repositionDeco(BAR);
        }
    }
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE h) {
    handle = h;
    if (std::string_view{__hyprland_api_get_hash()} != __hyprland_api_get_client_hash())
        throw std::runtime_error("[entropy-windows] built for another Hyprland");

    using namespace Config::Values;
    const auto add = [](auto value) {
        HyprlandAPI::addConfigValueV2(handle, value);
        return value;
    };
#define NAME(x) "plugin:entropy_windows:" x
    settings.enabled   = add(makeShared<CBoolValue>(NAME("enabled"), "draw title bars", true));
    settings.snap      = add(makeShared<CBoolValue>(NAME("snap"), "a window dragged to an edge of the screen takes that half, corner or all", true));
    settings.height    = add(makeShared<CIntValue>(NAME("height"), "height of a title bar", 28, SIntValueOptions{.min = 0, .max = 200}));
    settings.font      = add(makeShared<CStringValue>(NAME("font"), "font of a title bar", "monospace"));
    settings.fontSize  = add(makeShared<CIntValue>(NAME("font_size"), "size of its letters, in pixels", 20, SIntValueOptions{.min = 4, .max = 100}));
    settings.grab      = add(makeShared<CIntValue>(NAME("grab"), "how far outside the frame an edge can be grabbed", 10, SIntValueOptions{.min = 0, .max = 60}));
    settings.box       = add(makeShared<CColorValue>(NAME("col.box"), "the bar", 0xff040202));
    settings.text      = add(makeShared<CColorValue>(NAME("col.text"), "signs of the focused window", 0xffff6a60));
    settings.pale      = add(makeShared<CColorValue>(NAME("col.pale"), "title of the focused window, and the outline", 0xffffe8e0));
    settings.dim       = add(makeShared<CColorValue>(NAME("col.dim"), "everything on other windows", 0xffa83c3a));
    settings.focus     = add(makeShared<CColorValue>(NAME("col.focus"), "box behind the focused program's name, and under the pointer", 0xffffe8e0));
    settings.focusText = add(makeShared<CColorValue>(NAME("col.focus_text"), "letters on it", 0xff040202));
    settings.hot       = add(makeShared<CColorValue>(NAME("col.hot"), "box under the pointer on the close sign", 0xffe01414));
    settings.hotText   = add(makeShared<CColorValue>(NAME("col.hot_text"), "the sign on it", 0xff040202));
#undef NAME

    using Custom = Event::CEventBus::CCustomEvent;
    event        = makeShared<Custom>("entropy_windows", std::vector<Custom::eType>{Custom::TYPE_WINDOW, Custom::TYPE_STRING, Custom::TYPE_STRING, Custom::TYPE_INT, Custom::TYPE_INT});
    HyprlandAPI::addEvent(handle, event);
    HyprlandAPI::addLuaFunction(handle, "entropy_windows", "outline", luaOutline);
    HyprlandAPI::addLuaFunction(handle, "entropy_windows", "frame", luaFrame);
    HyprlandAPI::addLuaFunction(handle, "entropy_windows", "facts", luaFacts);
    HyprlandAPI::addLuaFunction(handle, "entropy_windows", "maximized", luaMaximized);
    HyprlandAPI::addLuaFunction(handle, "entropy_windows", "unfocus", luaUnfocus);
    HyprlandAPI::addLuaFunction(handle, "entropy_windows", "above", luaAbove);

    auto& on = Event::bus()->m_events;
    listeners.emplace_back(on.window.openEarly.listen(safely("a new window", giveBar)));
    listeners.emplace_back(on.window.open.listen(safely("a window that opens", giveBar)));
    listeners.emplace_back(on.window.title.listen(safely("a new title", [](const PHLWINDOW& w) {
        if (auto* const BAR = barOf(w))
            BAR->damageEntire();
    })));
    const auto look = [](const PHLWINDOW& w) {
        if (auto* const BAR = barOf(w))
            BAR->reconsider();
    };
    listeners.emplace_back(on.window.updateRules.listen(safely("a window's rules", look)));
    listeners.emplace_back(on.window.fullscreen.listen(safely("a change of the full screen", look)));
    listeners.emplace_back(on.config.reloaded.listen(safely("new settings", [] {
        // Every reload begins a new Lua, which knows our event by name but does not hear it (0.57.2): introduce it again.
        Event::bus()->m_events.pluginEventAdded.emit(event);
        redrawAll();
        sayMoved();     // whoever listens knows with it that we are here
        lookSoon();
    })));
    watchPointer();

    // A panel takes its room a moment after it opens, and Hyprland speaks for itself after a change of the screens.
    room = makeShared<CEventLoopTimer>(std::chrono::milliseconds{100}, [](SP<CEventLoopTimer>, void*) { guarded("the free room", [] { tellRoom(true); }); }, nullptr);
    g_pEventLoopManager->addTimer(room);
    listeners.emplace_back(on.layer.opened.listen(safely("a panel that opens", [](const PHLLS&) { lookSoon(); })));
    listeners.emplace_back(on.layer.closed.listen(safely("a panel that closes", [](const PHLLS&) { lookSoon(); })));
    listeners.emplace_back(on.monitor.layoutChanged.listen(safely("a change of the screens", [] { lookSoon(); })));
    listeners.emplace_back(on.window.openEarly.listen(safely("an X window", [](const PHLWINDOW& w) {
        if (w && w->backend().isX11())
            tellRoom(true); // Xwayland may have started with it
    })));
    listeners.emplace_back(on.window.active.listen(safely("another window in front", [](const PHLWINDOW&, Desktop::eFocusReason) { tellRoom(false); })));

    // Hyprland's start leaves some 25 MB freed and never used again. Once, when the desktop has settled: it takes 3 ms.
    tidy = makeShared<CEventLoopTimer>(std::chrono::seconds{40}, [](SP<CEventLoopTimer>, void*) { malloc_trim(0); }, nullptr);
    g_pEventLoopManager->addTimer(tidy);

    for (const auto& W : Desktop::windowState()->windows()) {
        if (Desktop::View::validMapped(W))
            giveBar(W);
    }
    HyprlandAPI::reloadConfig(); // the settings and the events are there only now

    return {"entropy_windows", "Title bars and window dragging", "Entropy", "1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    // Hyprland takes back windows' bars, settings and functions by itself, but an event it would keep, and with it a
    // pointer into code that is gone.
    // Every step is taken, whatever became of the one before.
    const auto step = [](const auto& f) noexcept {
        try {
            f();
        } catch (const std::exception& e) {
            std::cerr << "[entropy-windows] on the way out: " << e.what() << std::endl;
        } catch (...) {}
    };
    step(forgetFaults);
    step(leavePointer);
    step(forgetMoved);
    step([] {
        for (auto* const TIMER : {&tidy, &room}) {
            if (*TIMER && g_pEventLoopManager)
                g_pEventLoopManager->removeTimer(*TIMER);
            TIMER->reset();
        }
    });
    step([] { listeners.clear(); });
    step([] {
        if (event)
            HyprlandAPI::removeEvent(handle, event->m_name);
        event.reset();
    });
    step(forgetLetters);
    settings = {};
}
