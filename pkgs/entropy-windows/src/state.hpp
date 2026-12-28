// What the parts of the plugin share: the settings, and the list of title bars.
#pragma once

#include "guard.hpp"
#include "hypr.hpp"

class CTitleBar;

namespace Entropy {
    // Named like the HUD's colors, so that a theme sets the same words here and in its shell.toml.
    struct SSettings {
        SP<Config::Values::CBoolValue>   enabled, snap;
        SP<Config::Values::CIntValue>    height, fontSize, grab;
        SP<Config::Values::CStringValue> font;
        SP<Config::Values::CColorValue>  box, text, pale, dim, focus, focusText, hot, hotText;
    };

    inline HANDLE                                   handle = nullptr;
    inline SSettings                                settings;
    inline std::vector<WP<CTitleBar>>               bars;
    inline SP<Event::CEventBus::CCustomEvent>       event;

    void                                      watchPointer();
    void                                      leavePointer();
    void                                      forgetFaults();
    void                                      setOutline(const CBox& box); // where a window would go; nothing hides it
    CBox                                      frame(PHLWINDOW w);          // bar, window and the frame around both

    // Tells Lua what a person did: which window, what, where. All decisions are made there (20-windows.lua).
    inline void tell(PHLWINDOW w, const std::string& what, const std::string& zone = "", const Vector2D& at = {}) {
        if (event && w) {
            auto r = event->emit({PHLWINDOWREF{w}, what, zone, sc<int>(std::lround(at.x)), sc<int>(std::lround(at.y))});
#ifdef ENTROPY_TRACE
            std::ofstream{"/tmp/ew.log", std::ios::app} << what << " [" << zone << "] " << at.x << " " << at.y << " -> " << (r ? "ok" : r.error()) << std::endl;
#endif
        }
    }
}
