// Author: etonedemid
// From the key to what was picked: the picture of all screens, one picker at a time, and none while the screen is locked.
#pragma once
#include "show.hpp"

namespace capture {

struct Taken {
    std::unique_ptr<Desk> desk;     // with the pictures of its screens
    Choice choice;
    [[nodiscard]] Picture picture() const { return picture_of(desk->screens, choice); }
};

// FULLSCREEN: no picking, the screen that has the focus. Nothing when the person changed his mind, somebody else is picking, or the
// screen is locked. WAIT runs while the picture still stands, and can hold it (Show::hold).
using While = std::function<void(Show &, const Taken &)>;
entropy::Result<std::optional<Taken>> take(Mode mode, bool fullscreen, const While &wait = {});

// A word for the picker that runs. False when none does.
bool tell(std::string_view word);

// The screens as Hyprland places them.
entropy::Result<Desktop> desktop();

}
