// What the pointer does to a window: its title bar, its edges, moving it, and the screen's edges while it moves.
#include "bar.hpp"

#include <linux/input-event-codes.h>

using namespace Entropy;
using Desktop::View::validMapped;

namespace {
    constexpr double   STEP       = 4;   // pixels before a press becomes a drag
    constexpr uint32_t DOUBLE     = 400; // ms between two clicks
    constexpr double   CORNER     = 28;  // how far a corner reaches along the frame

    struct SHit {
        PHLWINDOW   window;
        CTitleBar*  bar   = nullptr; // over the title bar; the window owns it
        eSign       sign  = SIGN_NONE;
        int         edges = Layout::CORNER_NONE; // over the frame, or just outside it
    };

    struct {
        PHLWINDOWREF          pressed; // where the button went down on a title bar
        Vector2D              from;
        eSign                 sign = SIGN_NONE;
        std::set<uint32_t>    swallowed; // buttons whose release is ours too

        PHLWINDOWREF          lastClick;
        uint32_t              lastClickAt = 0;

        PHLWINDOWREF          hovered;
        bool                  ourCursor = false;

        PHLWINDOWREF          dragged; // a window on the move, whoever began it
        bool                  moving = false;
        std::string           zone;
        bool                  busy = false; // while we end one drag to begin the next

        bool                  sorting = false;
        UP<SEventLoopDoLaterLock> soon; // forgotten with the plugin
        CHyprSignalListener   ended, button, move, stage, active;
    } p;

    struct {
        CBox                                    box;
        PHLMONITORREF                           monitor;
        std::array<SP<Render::ITexture>, 2>     tex;
        float                                   scale = 0;
        uint32_t                                color = 0;
    } outline;

    const auto& drag() {
        return g_layoutManager->dragController();
    }

    Vector2D pointer() {
        return g_pInputManager->getMouseCoordsInternal();
    }

    PHLMONITOR monitorAt(const Vector2D& at) {
        return State::monitorState()->query().vec(at).run();
    }

    // The frame around bar and window.
    CBox frameOf(const PHLWINDOW& w) {
        const auto E = g_pDecorationPositioner->getWindowDecorationReserved(w);
        const auto B = w->getWindowMainSurfaceBox();
        return {B.x - E.topLeft.x, B.y - E.topLeft.y, B.w + E.topLeft.x + E.bottomRight.x, B.h + E.topLeft.y + E.bottomRight.y};
    }

    // Something of the shell lies over the windows here: a panel, a menu, the lock screen.
    bool covered(const Vector2D& at, const PHLMONITOR& monitor) {
        if (g_pSessionLockManager->isSessionLocked())
            return true;
        Vector2D local;
        PHLLS    layer;
        const auto HIT = Desktop::viewState()->hitTest();
        for (const auto L : {ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, ZWLR_LAYER_SHELL_V1_LAYER_TOP}) {
            if (HIT.layerSurfaceAt(at, &monitor->m_layerSurfaceLayers[L], &local, &layer))
                return true;
        }
        return !!HIT.layerPopupSurfaceAt(at, monitor, &local, &layer);
    }

    SHit hit(const Vector2D& at) {
        const auto MONITOR = monitorAt(at);
        if (!MONITOR || covered(at, MONITOR))
            return {};

        using namespace Desktop::View;
        const auto W = Desktop::viewState()->hitTest().windowAt(at, RESERVED_EXTENTS | INPUT_EXTENTS | ALLOW_FLOATING);
        if (!validMapped(W) || W->backend().traits().overrideRedirect || W->hasPopupAt(at) || Fullscreen::controller()->isFullscreen(W, Fullscreen::FSMODE_FULLSCREEN))
            return {};

        SHit found;
        found.window = W;
        if (auto* const BAR = barOf(W); BAR && BAR->shown() && BAR->reach().containsPoint(at)) {
            found.bar  = BAR;
            found.sign = BAR->signAt(at);
            return found;
        }

        // Tiles have neighbors: Hyprland knows better what moves with their edges. A maximized window has none to move.
        if (!W->isFloating() || maximized(W) || W->getWindowMainSurfaceBox().containsPoint(at))
            return found;
        const CBox F = frameOf(W), ZONE = F.copy().expand(sc<double>(settings.grab->value()));
        if (!ZONE.containsPoint(at))
            return found;
        const bool L = at.x < F.x + 2, R = at.x >= F.x + F.w - 2, T = at.y < F.y + 2, B = at.y >= F.y + F.h - 2;
        if (L || ((T || B) && at.x < F.x + CORNER))
            found.edges |= Layout::CORNER_LEFT;
        else if (R || ((T || B) && at.x >= F.x + F.w - CORNER))
            found.edges |= Layout::CORNER_RIGHT;
        if (T || ((L || R) && at.y < F.y + CORNER))
            found.edges |= Layout::CORNER_TOP;
        else if (B || ((L || R) && at.y >= F.y + F.h - CORNER))
            found.edges |= Layout::CORNER_BOTTOM;
        return found;
    }

    const char* cursorFor(int edges) {
        using namespace Layout;
        switch (edges) {
            case CORNER_TOPLEFT: return "nw-resize";
            case CORNER_TOPRIGHT: return "ne-resize";
            case CORNER_BOTTOMLEFT: return "sw-resize";
            case CORNER_BOTTOMRIGHT: return "se-resize";
            case CORNER_LEFT: return "w-resize";
            case CORNER_RIGHT: return "e-resize";
            case CORNER_TOP: return "n-resize";
            default: return "s-resize";
        }
    }

    void hover(const SHit& h) {
        if (const auto OLD = p.hovered.lock(); OLD && OLD != h.window) {
            if (auto* const BAR = barOf(OLD))
                BAR->point(SIGN_NONE);
        }
        p.hovered = h.window;
        if (auto* const BAR = h.window ? barOf(h.window) : nullptr)
            BAR->point(h.sign);
    }

    void raise(const PHLWINDOW& w) {
        if (Desktop::focusState()->window() != w)
            Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
        Desktop::windowState()->raise(w);
        w->presentation().updateDecorations();
        g_pHyprRenderer->damageWindow(w);
    }

    // Windows that are to stay above the others go back up after one was raised, before anything is drawn.
    void keepAbove() {
        std::vector<PHLWINDOW> above;
        for (const auto& W : Desktop::windowState()->windows()) {
            if (validMapped(W) && W->isFloating() && W->m_ruleApplicator->m_tagKeeper.isTagged("entropy-above"))
                above.emplace_back(W);
        }
        for (const auto& W : above)
            Desktop::windowState()->raise(W);
    }

    void keepAboveSoon() {
        if (std::exchange(p.sorting, true))
            return;
        p.soon = g_pEventLoopManager->doLaterLock(safely("keeping windows above", [] {
            p.sorting = false;
            keepAbove();
        }));
    }

    // ---- the outline of the place a window would take ------------------------------------------------------------------

    void damageOutline() {
        if (outline.box.w > 0)
            g_pHyprRenderer->damageBox(outline.box.copy().expand(2));
    }

    void drawOutline(const Event::SRenderStageEvent& e) {
        if (e.stage != RENDER_POST_WINDOWS || outline.box.w < 1 || !e.context || !e.monitor || e.monitor != outline.monitor.lock())
            return;
        const float SCALE = e.monitor->m_scale;
        const CBox  B     = outline.box.copy().translate(-e.monitor->m_position).scale(SCALE).round();
        const auto  COLOR = CHyprColor{sc<uint64_t>(settings.pale->value())};
        if (!outline.tex.front() || outline.scale != SCALE || outline.color != COLOR.getAsHex()) {
            outline.tex   = {dashes(sc<int>(B.w), false, SCALE, COLOR), dashes(sc<int>(B.h), true, SCALE, COLOR)};
            outline.scale = SCALE;
            outline.color = COLOR.getAsHex();
        }
        const auto& [ACROSS, UPRIGHT] = outline.tex;
        const auto line = [&](const SP<Render::ITexture>& tex, double x, double y) {
            if (!tex)
                return;
            CTexPassElement::SRenderData data;
            data.tex = tex;
            data.box = CBox{{x, y}, tex->m_size};
            g_pHyprRenderer->addPassElement(e.context->get(), makeUnique<CTexPassElement>(std::move(data)));
        };
        const double THICK = ACROSS ? ACROSS->m_size.y : 0;
        line(ACROSS, B.x, B.y);
        line(ACROSS, B.x, B.y + B.h - THICK);
        line(UPRIGHT, B.x, B.y);
        line(UPRIGHT, B.x + B.w - THICK, B.y);
    }

    // ---- dragging ------------------------------------------------------------------------------------------------------

    // The same numbers as KWin's: 20 px at the sides, 5 at the top, and the outer quarters of a side are its corners.
    std::string zoneAt(const Vector2D& at) {
        const auto M = monitorAt(at);
        if (!M)
            return "";
        const CBox AREA = M->logicalBoxMinusReserved();
        std::string side = at.x <= AREA.x + 20 ? "left" : at.x >= AREA.x + AREA.w - 20 ? "right" : "";
        if (!side.empty())
            return (at.y <= AREA.y + AREA.h / 4 ? "top" : at.y >= AREA.y + AREA.h * 3 / 4 ? "bottom" : "") + side;
        return at.y <= AREA.y + 5 ? "max" : "";
    }

    void setZone(const std::string& zone, const Vector2D& at) {
        if (zone == p.zone)
            return;
        p.zone = zone;
        tell(p.dragged.lock(), "zone", zone, at); // Lua answers with outline()
    }

    void begin(const PHLWINDOW& w, eMouseBindMode mode, int edges = Layout::CORNER_NONE) {
        const auto TARGET = w->layoutTarget();
        if (!TARGET)
            return;
        g_layoutManager->beginDragTarget(TARGET, mode, edges ? std::optional{sc<Layout::eRectCorner>(edges)} : std::nullopt);
    }

    // A drag is going on that we have not seen yet: from our bar, from Super + drag, or from a program's own title bar.
    void adopt(const PHLWINDOW& w, const Vector2D& at) {
        p.dragged = w;
        p.moving  = drag()->mode() == MBIND_MOVE;
        p.zone.clear();
        const auto& TAGS = w->m_ruleApplicator->m_tagKeeper;
        if (!w->isFloating() || (!TAGS.isTagged("entropy-snapped") && !TAGS.isTagged("entropy-max"))) {
            tell(w, "grab", "", at);
            return;
        }
        // Taken from its place at the edge, a window gets its own size back, under the pointer.
        const auto MODE = drag()->mode();
        const auto EDGE = drag()->m_forcedGrabbedCorner.value_or(sc<Layout::eRectCorner>(Layout::CORNER_NONE));
        p.busy          = true;
        g_layoutManager->endDragTarget();
        tell(w, p.moving ? "lift" : "loose", "", at);
        if (validMapped(w))
            begin(w, MODE, EDGE);
        p.busy = false;
    }

    void done() {
        if (p.busy)
            return;
        const auto W    = p.dragged.lock();
        const auto ZONE = std::exchange(p.zone, "");
        p.dragged.reset();
        setOutline({});
        if (validMapped(W))
            tell(W, p.moving && !ZONE.empty() ? "drop" : "done", ZONE, pointer());
    }

    void onMove(const Vector2D&, Event::SCallbackInfo& info) {
        const auto AT = pointer();

        // The button went down on a bar, and now the pointer travels: take the window along.
        if (const auto W = p.pressed.lock(); W && !p.sign && AT.distance(p.from) > STEP) {
            p.pressed.reset();
            hover({});
            if (validMapped(W))
                begin(W, MBIND_MOVE);
        }

        const auto TARGET = drag()->target();
        if (TARGET && drag()->mode() != MBIND_INVALID && !p.busy) {
            const auto W = TARGET->window();
            if (!W)
                return;
            if (p.dragged.lock() != W)
                adopt(W, AT);
            if (p.moving && W->isFloating())
                setZone(settings.snap->value() ? zoneAt(AT) : "", AT);
            return;
        }

        if (g_pInputManager->isConstrained() || PROTO::data->dndActive() || (g_pInputManager->hasHeldButtons() && !p.pressed))
            return;

        const auto H = hit(AT);
        hover(H);
        const bool OURS = H.window && (H.bar || H.edges);
        if (!OURS) {
            if (std::exchange(p.ourCursor, false))
                g_pHyprRenderer->setCursorFromName("left_ptr");
            return;
        }
        // Over a bar or a frame the pointer is in no program.
        info.cancelled = true;
        g_pSeatManager->setPointerFocus(nullptr, {});
        g_pHyprRenderer->setCursorFromName(H.edges ? cursorFor(H.edges) : "left_ptr");
        p.ourCursor = true;
        if (const auto M = monitorAt(AT); M && M != Desktop::focusState()->monitor())
            Desktop::focusState()->rawMonitorFocus(M);
    }

    void onButton(const IPointer::SButtonEvent& e, Event::SCallbackInfo& info) {
        const auto AT = pointer();
        keepAboveSoon();

        if (e.state == WL_POINTER_BUTTON_STATE_RELEASED) {
            if (!p.swallowed.erase(e.button))
                return;
            info.cancelled = true;
            if (e.button != BTN_LEFT)
                return;
            if (drag()->target())
                g_layoutManager->endDragTarget();
            const auto W    = std::exchange(p.pressed, PHLWINDOWREF{}).lock();
            const auto SIGN = std::exchange(p.sign, SIGN_NONE);
            if (!validMapped(W) || !SIGN)
                return;
            auto* const BAR = barOf(W);
            if (!BAR || BAR->signAt(AT) != SIGN)
                return;
            BAR->point(SIGN_NONE);
            tell(W, SIGN == SIGN_CLOSE ? "close" : SIGN == SIGN_MINIMIZE ? "minimize" : "toggle", "", AT);
            return;
        }

        // With a modifier held it is somebody's key binding; the pointer may also belong to a game.
        if (drag()->target() || g_pInputManager->isConstrained() || g_pInputManager->getModsFromAllKBs() & (Input::HL_MODIFIER_META | Input::HL_MODIFIER_ALT | Input::HL_MODIFIER_CTRL))
            return;

        const auto H = hit(AT);
        if (!H.window || (!H.bar && !H.edges))
            return;

        info.cancelled = true;
        p.swallowed.insert(e.button);
        if (g_pSeatManager->m_seatGrab) // a program's open menu closes, as with a click anywhere else
            g_pSeatManager->setGrab(nullptr);

        if (H.edges) {
            if (e.button == BTN_LEFT) {
                raise(H.window);
                begin(H.window, MBIND_RESIZE, H.edges);
            }
            return;
        }

        switch (e.button) {
            case BTN_LEFT: {
                p.pressed = H.window;
                p.sign    = H.sign;
                p.from    = AT;
                if (H.sign)
                    return;
                const bool TWICE = p.lastClick.lock() == H.window && e.timeMs - p.lastClickAt < DOUBLE;
                p.lastClick      = TWICE ? PHLWINDOWREF{} : PHLWINDOWREF{H.window};
                p.lastClickAt    = e.timeMs;
                raise(H.window);
                if (TWICE) {
                    p.pressed.reset();
                    tell(H.window, "toggle", "", AT);
                }
                return;
            }
            case BTN_RIGHT:
                raise(H.window);
                tell(H.window, "menu", "", AT);
                return;
            case BTN_MIDDLE: {
                Desktop::windowState()->lower(H.window);
                g_pHyprRenderer->damageWindow(H.window);
                const auto NEXT = hit(AT).window;
                if (NEXT && NEXT != H.window && Desktop::focusState()->window() == H.window)
                    Desktop::focusState()->fullWindowFocus(NEXT, Desktop::FOCUS_REASON_CLICK);
                return;
            }
            default: return;
        }
    }
}

void Entropy::setOutline(const CBox& box) {
    if (box == outline.box)
        return;
    damageOutline();
    outline         = {};
    outline.box     = box;
    outline.monitor = box.w > 0 ? monitorAt(box.middle()) : nullptr;
    damageOutline();
}

CBox Entropy::frame(PHLWINDOW w) {
    return frameOf(w);
}

void Entropy::watchPointer() {
    auto& mouse = Event::bus()->m_events.input.mouse;
    p.move      = mouse.move.listen(safely("a step of the pointer", onMove));
    p.button    = mouse.button.listen(safely("a press of a button", onButton));
    p.ended     = drag()->m_events.ended.listen(safely("the end of a drag", done));
    p.active    = Event::bus()->m_events.window.active.listen(safely("a change of the active window", [](const PHLWINDOW&, Desktop::eFocusReason) { keepAboveSoon(); }));
    p.stage     = Event::bus()->m_events.render.stage.listen(safely("drawing the outline", drawOutline));
}

void Entropy::leavePointer() {
    if (p.dragged && drag()->target())
        g_layoutManager->endDragTarget();
    setOutline({});
    p       = {};
    outline = {};
}
