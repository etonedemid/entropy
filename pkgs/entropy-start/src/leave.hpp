// Author: etonedemid
// The windows that are still open when somebody wants to leave: what their coming and going says about what the person wants.
#pragma once
#include "windows.hpp"
#include <entropy/owned.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace start {

// Is this a window that somebody may have work in? Hyprland's own dialogs are none: "Safe Mode" after a crash stays when it is asked to
// go, and "does not respond" comes by itself.
inline bool counts(const Window &window) { return window.mapped && window.name != "hyprland-dialog"; }

class Question {
public:
    enum class Answer : unsigned char { none, closed, stay };
    using Open = std::vector<std::pair<long, std::string>>;     // process and address, in order

    explicit Question(Open now, std::chrono::milliseconds patience = std::chrono::seconds(60), std::chrono::milliseconds moment = std::chrono::seconds(2))
        : open(std::move(now)), patience_(patience), moment_(moment), until(patience), soon(moment) {}

    // Those that have to go. A window for choosing a file belongs to the program that asked for it, and is no new one of the person's.
    static Open of(const std::vector<Window> &all) {
        Open out;
        for (const auto &window : all)
            if (counts(window)) out.emplace_back(window.name.starts_with("xdg-desktop-portal") ? 0 : window.process, window.address);
        std::ranges::sort(out);
        return out;
    }

    // NOW is nothing when Hyprland did not answer: then nothing has changed as far as we know.
    Answer look(const std::optional<Open> &now) {
        if (now && now->empty()) return Answer::closed;
        if (!now || *now == open) return until.over() || (cancelled && soon.over()) ? Answer::stay : Answer::none;
        until = entropy::Deadline(patience_), soon = entropy::Deadline(moment_);
        std::set<long> before, after;
        for (const auto &one : open) before.insert(one.first);
        for (const auto &one : *now) after.insert(one.first);
        // Something new was opened: the person goes on working.
        if (std::ranges::any_of(after, [&](long process) { return process && !before.contains(process); })) return Answer::stay;
        // A program that lost a window and keeps another was told "cancel", unless the rest follows in a moment. One that has a new window
        // in its place asks on: "save" in a new document leads to a window for its name.
        std::set<long> lost, more;
        for (const auto &one : open)
            if (!std::ranges::binary_search(*now, one)) lost.insert(one.first);
        for (const auto &one : *now)
            if (!std::ranges::binary_search(open, one)) more.insert(one.first);
        cancelled = std::ranges::any_of(lost, [&](long process) { return process && after.contains(process) && !more.contains(process); });
        open = *now;
        return Answer::none;
    }

private:
    Open open;
    std::chrono::milliseconds patience_, moment_;
    entropy::Deadline until, soon;
    bool cancelled = false;
};

}
