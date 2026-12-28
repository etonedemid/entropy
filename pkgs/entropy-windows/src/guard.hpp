// The way from Hyprland into the plugin. Hyprland calls us from C code, which no exception can cross: one that leaves us would
// end the session and every program in it. So every way in goes through here. What goes wrong switches the title bars off,
// says so in the log, and from then on every way in leads out again at once.
#pragma once

#include "hypr.hpp"

#include <functional>
#include <string_view>
#include <utility>

namespace Entropy {
    inline bool broken = false;

    void switchOff(std::string_view where, std::string_view why) noexcept;

#ifdef ENTROPY_FAULTS
    // For tests: /tmp/entropy-fault names the way in that is to fail.
    void failIfAsked(std::string_view where);
#else
    inline void failIfAsked(std::string_view) {}
#endif

    // What F returns, or OTHERWISE when that cannot be had. While nothing goes wrong this is one look at a bool.
    template <typename F, typename R = std::invoke_result_t<F&>>
    R guarded(std::string_view where, F&& f, std::type_identity_t<R> otherwise) noexcept {
        if (!broken) [[likely]] {
            try {
                failIfAsked(where);
                return f();
            } catch (const std::exception& e) {
                switchOff(where, e.what());
            } catch (...) { switchOff(where, "no reason given"); }
        }
        return otherwise;
    }

    template <typename F>
        requires std::is_void_v<std::invoke_result_t<F&>>
    void guarded(std::string_view where, F&& f) noexcept {
        guarded(where, [&] { f(); return true; }, false);
    }

    // F for Hyprland to call, now and then or later.
    template <typename F>
    auto safely(std::string_view where, F f) {
        return [where, f = std::move(f)]<typename... A>(A&&... with) noexcept
            requires std::invocable<const F&, A...>
        { guarded(where, [&] { std::invoke(f, std::forward<A>(with)...); }); };
    }
}
