// Author: etonedemid
// The app icons in the shell's dock, menu and bar: a set of drawings, in the colors of the theme (docs/icons.md).
#pragma once
#include "colors.hpp"
#include <entropy/lock.hpp>

namespace theme {

std::string icon_set();     // the name of the folder of the set in use

// Draws the set beside the one in use; put() then changes the two over. While it lives nobody else draws.
// Without a palette it is the theme's in use, read once nobody else draws: an older one would land last.
class IconSet {
    entropy::Lock lock;
    bool names_changed = false, same = false;
    explicit IconSet(entropy::Lock l) : lock(std::move(l)) {}
public:
    static entropy::Result<IconSet> draw(const Palette *palette);
    entropy::Result<> put();
};
// What put() leaves for later.
void sweep_icons();

// The templates of one folder, for a preview: SET's *.svg.tpl into OUT.
entropy::Result<> draw_icon_templates(const Palette &palette, const std::string &set, const std::string &out);

}
