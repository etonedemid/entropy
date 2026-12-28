#include "bar.hpp"

#include <iostream>

namespace Entropy {
    static UP<SEventLoopDoLaterLock> later; // forgotten with the plugin

    // Not at once: whoever called us may be in the middle of its list of windows.
    static void clearUp() {
        leavePointer();
        for (const auto& B : std::vector{bars}) {
            if (const auto BAR = B.lock())
                BAR->hide();
        }
    }

    void switchOff(std::string_view where, std::string_view why) noexcept {
        if (std::exchange(broken, true))
            return;
        try {
            const auto SAID = std::format("[entropy-windows] {} went wrong: {}. The title bars are off. To try again: entropy-windows bars off; entropy-windows bars on", where, why);
            std::cerr << SAID << std::endl; // the journal; Hyprland's own log goes with the session
            Log::logger->log(Log::ERR, SAID);
            later = g_pEventLoopManager->doLaterLock([] {
                try {
                    clearUp();
                } catch (...) {} // there is nothing left to switch off
            });
        } catch (...) {}         // the bars stay where they are, but nothing of ours runs any more
    }

    void forgetFaults() {
        later.reset();
    }

#ifdef ENTROPY_FAULTS
    void failIfAsked(std::string_view where) {
        std::ifstream file{"/tmp/entropy-fault"};
        if (std::string asked; std::getline(file, asked) && asked == where)
            throw std::runtime_error{"as the test wants it"};
    }
#endif
}
