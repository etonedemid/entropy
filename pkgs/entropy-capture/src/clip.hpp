// Author: etonedemid
// The clipboard. In Wayland its content stays with the program that put it there, so one of ours stays until something else is copied.
#pragma once
#include "places.hpp"

namespace capture {

// When this is back, WHAT can be pasted. SECRET: the clipboard's history is asked to forget it.
entropy::Result<> to_clipboard(std::string what, std::string_view type, bool secret = false);
// The one that stays: `entropy-capture hold-clipboard [--secret] TYPE...`, and it reads what to hold.
int hold_clipboard(Texts words);

}
