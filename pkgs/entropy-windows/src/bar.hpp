// The title bar of one window: name, title, and the signs to minimize, maximize and close it.
#pragma once

#include "letters.hpp"
#include "state.hpp"

class CTitleBar : public IHyprWindowDecoration {
  public:
    explicit CTitleBar(PHLWINDOW w);
    ~CTitleBar() override;

    // What Hyprland calls. Each goes through guarded().
    SDecorationPositioningInfo getPositioningInfo() noexcept override;
    void                       onPositioningReply(const SDecorationPositioningReply& reply) noexcept override;
    void                       draw(Render::CRenderContext& ctx, PHLMONITOR monitor, float const& a, const Render::SWindowRenderPresentation& presentation) noexcept override;
    eDecorationType            getDecorationType() noexcept override;
    void                       updateWindow(PHLWINDOW w) noexcept override;
    void                       damageEntire() noexcept override;
    eDecorationLayer           getDecorationLayer() noexcept override;
    uint64_t                   getDecorationFlags() noexcept override;
    std::string                getDisplayName() noexcept override;

    // Asks again whether this window needs a bar of ours; the program may have changed its mind.
    void                       reconsider();
    bool                       shown() const;
    CBox                       box() const; // on the desktop
    CBox                       reach() const; // where a press belongs to it: to the edge of the screen when maximized
    Entropy::eSign             signAt(const Vector2D& at) const;
    void                       point(Entropy::eSign at);
    void                       forget(); // draw anew
    void                       tellMaximized(std::optional<bool> on = {});
    void                       hide(); // for good, after a fault

    PHLWINDOWREF               m_window;
    WP<CTitleBar>              m_me;

  private:
    bool                       wanted() const;
    void                       show(bool on);
    void                       wish(const Desktop::View::SBackendStateRequest& wish);
    void                       paint(Render::CRenderContext& ctx, PHLMONITOR monitor, float a, const Render::SWindowRenderPresentation& presentation);
    void                       damage();

    std::optional<bool>        m_maximized; // what Lua says it is
    bool                       m_shown  = false;
    Entropy::eSign             m_hover  = Entropy::SIGN_NONE;
    CBox                       m_box    = {}; // from the middle of the window's top edge
    CBox                       m_place  = {}; // where the window was last

    // Per scale, because a window can stand on two monitors at once.
    struct SDrawn {
        Entropy::SLabel      what;
        Entropy::SDrawnLabel as;
    };
    std::map<float, SDrawn> m_labels;

    struct {
        CHyprSignalListener commit, geometry, traits, state;
    } m_listeners;
};

namespace Entropy {
    CTitleBar* barOf(PHLWINDOW w);
    void       giveBar(PHLWINDOW w);
    void       sayMoved();
    void       forgetMoved();
    bool       maximized(PHLWINDOW w);
    // The states a Wayland program was last told it is in, as numbers of xdg_toplevel; for tests.
    std::string toldTo(PHLWINDOW w);
}
