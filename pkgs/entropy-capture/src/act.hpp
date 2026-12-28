// Author: etonedemid
// What the keys, the menu and the scripts ask for. Each gets the words behind its name and says how it went.
#pragma once
#include "places.hpp"

namespace capture {

int shot(Texts words);              // entropy-capture-screenshot
int region(Texts words);            // entropy-capture-region
int text(Texts words);              // entropy-capture-text
int qr(Texts words);                // entropy-capture-qr
int color(Texts words);

int record(Texts words);            // entropy-capture-screenrecording
int recorder(Texts words);          // entropy-capture-screenrecording-process
int keep_recording(Texts words);    // the one that stays beside the recorder
int finish_recording(Texts words);  // and the one that comes after it

}
