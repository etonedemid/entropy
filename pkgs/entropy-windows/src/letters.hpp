// Letters and signs as textures: hard-edged, on whole pixels of the screen, whatever its scale.
#pragma once

#include "hypr.hpp"

namespace Entropy {
    enum eSign : uint8_t {
        SIGN_NONE = 0,
        SIGN_MINIMIZE,
        SIGN_MAXIMIZE,
        SIGN_RESTORE,
        SIGN_CLOSE,
    };

    struct SLabel {
        std::string tag, title;
        bool        focused = false;
        int         width   = 0; // room for both, in pixels of the screen
        float       scale   = 1.F;

        bool        operator==(const SLabel&) const = default;
    };

    struct SDrawnLabel {
        SP<Render::ITexture> tex;
        bool                 whole = false; // nothing had to be cut
    };

    // The program's name, then the title. Width of the texture is what it needs, at most `width`.
    SDrawnLabel          drawLabel(const SLabel& label, int height);
    // One sign in the middle of a square cell.
    SP<Render::ITexture> sign(eSign which, int cell, float scale, const CHyprColor& color);
    // Dashes along a line of `length` pixels, one way or the other.
    SP<Render::ITexture> dashes(int length, bool upright, float scale, const CHyprColor& color);
    void                 forgetLetters();
}
