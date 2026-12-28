#include "bar.hpp"
#include "names.hpp"

#include <cstring>

using namespace Entropy;

// ---- who draws the title bar -------------------------------------------------------------------------------------------
// Decided the way KWin does it, by what the program negotiated:
//   xdg-decoration      asked for its own: none of ours. Asked for ours, or for nothing: ours.
//   the older KDE one   the same. GTK programs speak this one, and say "mine" when they have a header bar.
//   neither             the program draws its own.
//   X11                 ours, unless the Motif hints say "no decorations", or it is a menu, a splash or a tooltip.

struct SFreeReply {
    void operator()(xcb_get_property_reply_t* r) const {
        std::free(r);
    }
};

// Asks Xwayland and waits for the answer, as Hyprland itself does for every property of an X11 window.
static bool motifWantsNone(const PHLWINDOW& w) {
    const auto* const BACKEND = dynamic_cast<const Desktop::View::CX11Backend*>(&w->backend());
    const auto        SURF    = BACKEND ? BACKEND->m_xwaylandSurface.lock() : nullptr;
    auto* const       X       = SURF && g_pXWayland && g_pXWayland->m_wm ? g_pXWayland->m_wm->getConnection() : nullptr;
    // Hyprland asks for the atoms anew whenever an Xwayland starts.
    const auto HINTS = HYPRATOMS.find("_MOTIF_WM_HINTS");
    if (!X || xcb_connection_has_error(X) || HINTS == HYPRATOMS.end() || HINTS->second == XCB_ATOM_NONE)
        return false;

    const std::unique_ptr<xcb_get_property_reply_t, SFreeReply> REPLY{
        xcb_get_property_reply(X, xcb_get_property(X, 0, SURF->m_xID, HINTS->second, XCB_GET_PROPERTY_TYPE_ANY, 0, 5), nullptr)};
    std::array<uint32_t, 3> hints = {}; // which of them count, functions, decorations
    if (!REPLY || REPLY->format != 32 || std::cmp_less(xcb_get_property_value_length(REPLY.get()), sizeof hints))
        return false;
    std::memcpy(hints.data(), xcb_get_property_value(REPLY.get()), sizeof hints);
    return (hints[0] & 2 /* the third number */) && hints[2] == 0;
}

static SP<CXDGToplevelResource> toplevelOf(const PHLWINDOW& w) {
    const auto SURF = w->backend().isX11() ? nullptr : w->backend().surface();
    if (!SURF || !SURF->m_role || SURF->m_role->role() != SURFACE_ROLE_XDG_SHELL)
        return nullptr;
    const auto XDG = sc<CXDGSurfaceRole*>(SURF->m_role.get())->m_xdgSurface.lock();
    return XDG ? XDG->m_toplevel.lock() : nullptr;
}

std::string Entropy::toldTo(PHLWINDOW w) {
    std::string out;
    if (const auto TOP = toplevelOf(w)) {
        for (const auto STATE : TOP->m_pendingApply.states)
            out += (out.empty() ? "" : " ") + std::to_string(sc<int>(STATE));
    }
    return out;
}

// Hyprland tells every program it is maximized, whatever it is, so that none draws a shadow of its own: it could not cut
// that off again. A program that has our bar draws none, and hears the truth.
void CTitleBar::tellMaximized(std::optional<bool> on) {
    const auto W = m_window.lock();
    if (on)
        m_maximized = on;
    if (!W || !m_maximized)
        return;
    if (const auto TOP = toplevelOf(W))
        TOP->setMaximized(*m_maximized || !m_shown);
    else
        W->backend().setMaximized(*m_maximized);
    damage();
}

static bool programWantsBar(const PHLWINDOW& w) {
    if (w->backend().isX11())
        return !motifWantsNone(w);

    const auto SURF = w->backend().surface();
    if (!SURF)
        return false;

    if (const auto TOP = toplevelOf(w); PROTO::xdgDecoration && TOP && TOP->m_resource) {
        const auto& ALL = PROTO::xdgDecoration->m_decorations;
        if (const auto IT = ALL.find(TOP->m_resource->resource()); IT != ALL.end())
            return IT->second->mostRecentlyRequested != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
    }
    if (PROTO::serverDecorationKDE) {
        for (const auto& D : PROTO::serverDecorationKDE->m_decos) {
            if (D->m_surf == SURF)
                return D->m_mostRecentlyRequested == ORG_KDE_KWIN_SERVER_DECORATION_MODE_SERVER;
        }
    }
    return false;
}

bool Entropy::maximized(PHLWINDOW w) {
    return w->m_ruleApplicator->m_tagKeeper.isTagged("entropy-max") || Fullscreen::controller()->isFullscreen(w, Fullscreen::FSMODE_MAXIMIZED);
}

bool CTitleBar::wanted() const {
    const auto W = m_window.lock();
    if (!W || !settings.enabled->value() || !W->m_ruleApplicator->decorate().valueOrDefault() || Fullscreen::controller()->isFullscreen(W, Fullscreen::FSMODE_FULLSCREEN))
        return false;
    const auto TRAITS = W->backend().traits();
    if (TRAITS.overrideRedirect || TRAITS.suggestsNoBorder)
        return false;
    const auto& TAGS = W->m_ruleApplicator->m_tagKeeper;
    if (TAGS.isTagged("entropy-no-bar"))
        return false;
    return TAGS.isTagged("entropy-bar") || programWantsBar(W);
}

// ---- the decoration ----------------------------------------------------------------------------------------------------

CTitleBar::CTitleBar(PHLWINDOW w) : IHyprWindowDecoration(w), m_window(w) {
    auto& ask = w->backend().m_events;
    // A program can ask for another title bar at any time; its next picture follows the answer. Looking costs a table lookup.
    if (!w->backend().isX11())
        m_listeners.commit = ask.commit.listen(safely("a window's picture", [this](bool) { reconsider(); }));
    else {
        m_listeners.geometry = ask.geometryChanged.listen(safely("a window's place", [this](const CBox&) { reconsider(); }));
        m_listeners.traits   = ask.traitsChanged.listen(safely("a window's kind", [this](const Desktop::View::SBackendTraits&) { reconsider(); }));
    }
    m_listeners.state = ask.stateRequest.listen(safely("a window's wish", [this](const Desktop::View::SBackendStateRequest& asked) { wish(asked); }));
    m_shown           = wanted();
}

// Its own minimize and maximize buttons. Hyprland drops the wish to be maximized (default/hypr/windows.lua), Lua grants it.
void CTitleBar::wish(const Desktop::View::SBackendStateRequest& wish) {
    const auto W = m_window.lock();
    if (!Desktop::View::validMapped(W))
        return;
    if (wish.minimized.value_or(false)) // Hyprland 0.57 does nothing with it
        tell(W, "minimize");
    // Whoever draws its own bar believes it is maximized all the time, so its button can only mean "the other way".
    else if (wish.maximized.has_value() && !wish.fullscreen.value_or(false))
        tell(W, !m_shown ? "toggle" : *wish.maximized ? "maximize" : "unmaximize");
}

CTitleBar::~CTitleBar() {
    std::erase_if(bars, [this](const auto& b) { return b.expired() || b.get() == this; });
}

SDecorationPositioningInfo CTitleBar::getPositioningInfo() noexcept {
    SDecorationPositioningInfo info;
    info.policy         = DECORATION_POSITION_STICKY;
    info.edges          = DECORATION_EDGE_TOP;
    info.priority       = 10005; // the frame has 10000: the bar comes first, and the frame goes around both
    info.reserved       = true;
    info.desiredExtents = {{0.0, guarded("the size of a bar", [&] { return m_shown ? sc<double>(settings.height->value()) : 0.0; }, 0.0)}, {0.0, 0.0}};
    return info;
}

void CTitleBar::onPositioningReply(const SDecorationPositioningReply& reply) noexcept {
    guarded("the place of a bar", [&] { m_box = reply.assignedGeometry; });
}

eDecorationType CTitleBar::getDecorationType() noexcept {
    return DECORATION_CUSTOM;
}

eDecorationLayer CTitleBar::getDecorationLayer() noexcept {
    return DECORATION_LAYER_UNDER;
}

uint64_t CTitleBar::getDecorationFlags() noexcept {
    return m_shown && !broken ? DECORATION_ALLOWS_MOUSE_INPUT | DECORATION_PART_OF_MAIN_WINDOW : 0;
}

std::string CTitleBar::getDisplayName() noexcept {
    return guarded("the name of a bar", [] { return std::string{"Entropy title bar"}; }, "");
}

void CTitleBar::updateWindow(PHLWINDOW) noexcept {
    guarded("a change of a window", [&] {
        reconsider();
        damage();
        if (const auto W = m_window.lock(); Desktop::View::validMapped(W)) {
            if (const CBox NOW = W->getWindowMainSurfaceBox(); NOW != m_place) {
                m_place = NOW;
                sayMoved();
            }
        }
    });
}

void CTitleBar::damageEntire() noexcept {
    guarded("drawing a bar anew", [&] { damage(); });
}

void CTitleBar::damage() {
    if (m_shown && m_window)
        g_pHyprRenderer->damageBox(box().expand(1));
}

void CTitleBar::reconsider() {
    if (const bool NOW = wanted(); NOW != m_shown)
        show(NOW);
}

void CTitleBar::show(bool on) {
    damage();
    m_shown = on;
    g_pDecorationPositioner->repositionDeco(this);
    if (const auto W = m_window.lock()) {
        g_pDecorationPositioner->forceRecalcFor(W);
        if (W->layoutTarget())
            W->layoutTarget()->recalc();
    }
    tellMaximized();
    damage();
}

void CTitleBar::hide() {
    if (m_shown)
        show(false);
    m_labels.clear();
}

bool CTitleBar::shown() const {
    return m_shown;
}

CBox CTitleBar::box() const {
    const auto W = m_window.lock();
    if (!W || !m_shown)
        return {};
    return m_box.copy().translate(g_pDecorationPositioner->getEdgeDefinedPoint(DECORATION_EDGE_TOP, m_window));
}

CBox CTitleBar::reach() const {
    const auto W = m_window.lock();
    const auto B = box();
    if (!W || B.empty() || !maximized(W))
        return B;
    // Thrown into the corner of the screen, the pointer is on the close sign, not on the frame around it.
    const auto E = g_pDecorationPositioner->getWindowDecorationReserved(W);
    const double TOP = E.topLeft.y - B.h;
    return {B.x - E.topLeft.x, B.y - TOP, B.w + E.topLeft.x + E.bottomRight.x, B.h + TOP};
}

eSign CTitleBar::signAt(const Vector2D& at) const {
    const auto B = box();
    if (!reach().containsPoint(at))
        return SIGN_NONE;
    switch (sc<int>(std::max(0.0, B.x + B.w - at.x) / B.h)) {
        case 0: return SIGN_CLOSE;
        case 1: return SIGN_MAXIMIZE;
        case 2: return SIGN_MINIMIZE;
        default: return SIGN_NONE;
    }
}

void CTitleBar::point(eSign at) {
    if (at == m_hover)
        return;
    m_hover = at;
    damage();
}

void CTitleBar::forget() {
    m_labels.clear();
    damage();
}

// "Home — Dolphin" next to a tag that says Dolphin is one Dolphin too many.
static std::string titleFor(const std::string& title, const std::string& name, const std::string& id) {
    if (title == name || title == id)
        return "";
    for (const std::string_view SEP : {" \u2014 ", " \u2013 ", " - "}) {
        if (title.size() > SEP.size() + name.size() && title.ends_with(name) && std::string_view{title}.substr(0, title.size() - name.size()).ends_with(SEP))
            return title.substr(0, title.size() - name.size() - SEP.size());
    }
    return title;
}

void CTitleBar::draw(Render::CRenderContext& ctx, PHLMONITOR monitor, float const& a, const Render::SWindowRenderPresentation& presentation) noexcept {
    guarded("drawing a bar", [&] { paint(ctx, monitor, a, presentation); });
}

void CTitleBar::paint(Render::CRenderContext& ctx, PHLMONITOR monitor, float a, const Render::SWindowRenderPresentation& presentation) {
    const auto W = m_window.lock();
    if (!m_shown || !Desktop::View::validMapped(W) || !monitor)
        return;

    const float SCALE = monitor->m_scale;
    const CBox  B     = box().translate(presentation.workspaceOffset + presentation.floatingOffset - monitor->m_position).scale(SCALE).round();
    if (B.w < 1 || B.h < 1)
        return;

    const auto rect = [&](const CBox& at, int64_t color) {
        CRectPassElement::SRectData data;
        data.box   = at;
        data.color = CHyprColor{sc<uint64_t>(color)};
        data.color.a *= a;
        g_pHyprRenderer->addPassElement(ctx, makeUnique<CRectPassElement>(data));
    };
    const auto picture = [&](SP<Render::ITexture> tex, const Vector2D& at) {
        if (!tex)
            return;
        CTexPassElement::SRenderData data;
        data.tex = tex;
        data.box = CBox{at, tex->m_size};
        data.a   = a;
        g_pHyprRenderer->addPassElement(ctx, makeUnique<CTexPassElement>(std::move(data)));
    };

    rect(B, settings.box->value());

    const bool  FOCUSED = Desktop::focusState()->window() == W;
    const int   CELL    = sc<int>(B.h); // the signs' cells are square
    const auto  NAME    = names.of(W->metadata().appID());

    auto&       label = m_labels[SCALE];
    SLabel      want{.tag = NAME, .title = titleFor(W->metadata().title(), NAME, W->metadata().appID()), .focused = FOCUSED, .width = sc<int>(B.w) - 3 * CELL, .scale = SCALE};
    // While the window is being resized, a label that fits stays as it is.
    if (label.as.whole && label.as.tex && label.as.tex->m_size.x <= want.width)
        label.what.width = want.width;
    if (!(label.what == want)) {
        label.what = want;
        label.as   = drawLabel(want, CELL);
    }
    picture(label.as.tex, B.pos());

    const std::array<std::pair<eSign, eSign>, 3> CELLS = {{{SIGN_MINIMIZE, SIGN_MINIMIZE}, {SIGN_MAXIMIZE, maximized(W) ? SIGN_RESTORE : SIGN_MAXIMIZE}, {SIGN_CLOSE, SIGN_CLOSE}}};
    for (size_t i = 0; i < CELLS.size(); i++) {
        const auto [WHICH, SHAPE] = CELLS.at(i);
        const CBox AT{B.x + B.w - CELL * sc<double>(CELLS.size() - i), B.y, sc<double>(CELL), sc<double>(CELL)};
        if (AT.x < B.x)
            continue;
        const bool HOVER = m_hover == WHICH, DANGER = WHICH == SIGN_CLOSE;
        if (HOVER)
            rect(AT, DANGER ? settings.hot->value() : settings.focus->value());
        const auto INK = HOVER ? (DANGER ? settings.hotText : settings.focusText) : FOCUSED ? settings.text : settings.dim;
        picture(sign(SHAPE, CELL, SCALE, CHyprColor{sc<uint64_t>(INK->value())}), AT.pos());
    }
}

// ---- where they are ----------------------------------------------------------------------------------------------------
// Hyprland tells the shell when a window comes, goes or has the keyboard, but not that one has another place now. We do, once
// it rests there: "entropymoved" among Hyprland's own events. The moving wallpaper would have to ask all the time otherwise.

static struct {
    SP<CEventLoopTimer> rest;
    bool                again = false; // moved once more since the timer began
} moving;

void Entropy::sayMoved() {
    constexpr auto REST = std::chrono::milliseconds{200};
    if (moving.rest && moving.rest->armed()) {
        moving.again = true;
        return;
    }
    if (!moving.rest) {
        moving.rest = makeShared<CEventLoopTimer>(std::nullopt, [REST](SP<CEventLoopTimer> self, void*) {
            guarded("telling that windows moved", [&] {
                if (std::exchange(moving.again, false))
                    self->updateTimeout(REST);
                else
                    IPC::Socket2::sock()->postEvent({.event = "entropymoved", .data = ""});
            });
        }, nullptr);
        g_pEventLoopManager->addTimer(moving.rest);
    }
    moving.rest->updateTimeout(REST);
}

void Entropy::forgetMoved() {
    if (moving.rest && g_pEventLoopManager)
        g_pEventLoopManager->removeTimer(moving.rest);
    moving = {};
}

// ---- every window has one ----------------------------------------------------------------------------------------------

CTitleBar* Entropy::barOf(PHLWINDOW w) {
    const auto IT = std::ranges::find_if(bars, [&](const auto& b) { return !b.expired() && b->m_window == w; });
    return !w || IT == bars.end() ? nullptr : IT->get();
}

void Entropy::giveBar(PHLWINDOW w) {
    if (!w || barOf(w))
        return;
    auto bar  = makeShared<CTitleBar>(w);
    bar->m_me = bar;
    bars.emplace_back(bar);
    HyprlandAPI::addWindowDecoration(handle, w, std::move(bar));
}
